# Полное сообщение AMQP 1.0

`Message` хранит секции отдельно от совместимого представления Proton. Чтение,
пересылка и типизированное изменение работают со всеми типами AMQP 1.0.
`getSections()` возвращает упорядоченный список `name`, `value`, `encoded`.
`encoded` содержит исходные байты конкретной секции, включая descriptor.
`setSections()` заменяет сообщение целиком; поле `encoded` при записи игнорируется:
источником значений служит `value`. `getSection($name)` возвращает `status`
(`present`/`absent`) и список `sections`. Имена чувствительны к регистру.

| Секция | Тип значения | Число секций |
|---|---|---|
| header | list, до пяти полей | 0–1 |
| delivery-annotations | map, ключи symbol/ulong | 0–1 |
| message-annotations | map, ключи symbol/ulong | 0–1 |
| properties | list, до тринадцати полей | 0–1 |
| application-properties | map, строковые ключи, простые значения | 0–1 |
| data | binary | 0–несколько |
| amqp-sequence | list | 0–несколько |
| amqp-value | любой AMQP-тип, включая null | 0–1 |
| footer | map, ключи symbol/ulong | 0–1 |

Секции следуют в протокольном порядке. Смешение форм тела запрещено; отсутствие
тела допустимо. `setSection($name, $value)` заменяет секцию, а `null` удаляет её.
Замена тела удаляет все прежние секции тела независимо от формы. Для нескольких
`data`/`amqp-sequence` используйте `setSections()`. Карты проверяются на повторные
канонически закодированные ключи; PHP-приведение ключей не применяется.

## Типизированные значения

Значение имеет вид `['type' => 'ulong', 'value' => '18446744073709551615']`.
Числа заданной ширины хранятся десятичными строками, включая небольшие числа:
это обеспечивает одинаковое поведение PHP 7.4–8.5 и не зависит от PHP int.

| type | value |
|---|---|
| null | PHP null |
| bool | PHP bool |
| ubyte, ushort, uint, ulong | десятичная строка в диапазоне 8/16/32/64 бит |
| byte, short, int, long | десятичная строка со знаком в диапазоне 8/16/32/64 бит |
| timestamp | знаковая 64-битная строка, миллисекунды Unix epoch |
| char | десятичная строка Unicode scalar value, без surrogate |
| float, decimal32 | 8 шестнадцатеричных цифр точного битового представления |
| double, decimal64 | 16 шестнадцатеричных цифр точного битового представления |
| decimal128, uuid | ровно 16 исходных байтов |
| binary | произвольные байты PHP string |
| string | UTF-8 PHP string, включая NUL |
| symbol | ASCII PHP string |
| list | упорядоченный список типизированных узлов |
| map | список пар `[типизированный ключ, типизированное значение]` |
| described | пара `[descriptor, значение]`, descriptor — ulong либо symbol |
| array | список узлов общего `elementType`, дополнительные поля ниже |

`array` содержит `elementType`, `described` (bool), `value`. Узлы `value` имеют
указанный базовый тип. При `described=true` нужен `descriptor`; для цепочки общих
described-конструкторов используется список `descriptors` вместо `descriptor`.
Общий конструктор хранится и для пустого массива. Допустимы вложенные массивы;
`null` и `described` не используются как базовый `elementType`.
Декодирование нормализует компактные целые в соответствующий тип, регистр hex
в нижний и десятичную запись числа; исходное кодирование остаётся в `encoded`.
IEEE-754 сохраняется без преобразования в PHP float, включая signed zero и NaN payload.

## Поля header и properties

`getHeaderFields()` и `getPropertyFields()` возвращают все известные поля:
`status` (`absent`/`null`/`present`), `value` (типизированный узел либо null),
`default` (типизированный протокольный default либо null). Отсутствие значения
не заменяется значением по умолчанию. Явный AMQP null сохраняется отдельным узлом.
Пустые string/binary/list/map и явно переданный default остаются `present`.

Header: `durable` (bool, default false), `priority` (ubyte, default 4), `ttl`
(uint), `first-acquirer` (bool, default false), `delivery-count` (uint, default 0).
Properties: `message-id`, `user-id`, `to`, `subject`, `reply-to`, `correlation-id`,
`content-type`, `content-encoding`, `absolute-expiry-time`, `creation-time`,
`group-id`, `group-sequence`, `reply-to-group-id`. Оба идентификатора допускают
ulong/uuid/binary/string; user-id — binary; content-* — symbol; времена — timestamp;
group-sequence — uint; остальные поля — string.

`setHeaderFields()`/`setPropertyFields()` заменяют соответствующий список полей;
пропуски перед последним указанным полем кодируются явным AMQP null, последующие
поля отсутствуют. Неизвестные имена и неверные типы вызывают исключение.

```php
$typed = static function ($type, $value) { return ['type'=>$type, 'value'=>$value]; };
$message = (new Artemis\Message())->setSections([
    ['name'=>'data', 'value'=>$typed('binary', "first\0part")],
    ['name'=>'data', 'value'=>$typed('binary', '')],
    ['name'=>'footer', 'value'=>$typed('map', [
        [$typed('symbol', 'checksum'), $typed('binary', "\x00\xff")],
    ])],
]);
$message->setPropertyFields(['creation-time'=>$typed('timestamp', '1735689600000')]);
$sender->send($message);
$capture = $sender->getLastDelivery();
$snapshot = $capture->getMessage();
$delivery = $receiver->receiveDelivery(5000);
if ($delivery !== null) {
    $incoming = $delivery->getMessage();
    foreach ($incoming->getSections() as $section) {
        // Секция содержит точный тип, значение и принятые байты.
    }
    $delivery->accept();
}
```

## Исходные байты и доставка

`fromEncoded()` проверяет все секции до создания сообщения. `toEncoded()`
возвращает текущие байты без повторного кодирования неизменённого сообщения.
`getReceivedEncoded()` возвращает неизменный сетевой оригинал либо null для
локального/fromEncoded сообщения. Локальные setters его не изменяют.
`getPreparedEncoded()` — байты последней подготовки объекта к отправке, либо null;
вызов `toEncoded()` подготовкой к отправке не считается. Этот снимок не означает
доставку брокеру: результат определяется outcome.

| Режим | Получение сообщения и метаданных |
|---|---|
| send(), Transaction::send() | Sender::getLastDelivery() |
| sendBatch() | `delivery` в каждой строке результата, null если подготовка не состоялась |
| sendAsync() | Operation::getDelivery(), Sender::getLastDelivery() |
| receive() | Message::getDeliveryInfo(), автоматический ACCEPTED после полной проверки |
| receiveDelivery(), receiveAsync() | Delivery::getMessage(), Delivery::getInfo(), явный settlement |

`Delivery::getInfo()` содержит `direction`, `phase`, точные байты `tag`,
`messageFormat`, `localSettled`, `remoteSettled`, `buffered`, типизированные
`localState`/`remoteState`, `outcome`, `outcomeUnknown`, `local`/`remote`
disposition (sectionNumber/Offset, failed/undeliverable, data/annotations,
condition с info). Нулевые состояния Proton — его текущие API-значения;
они не доказывают, что поле явно передавалось по сети. `source` обозначает источник.
Локальная отправка всегда использует message-format=0. В транзакции принятие
отправки не заменяет результат commit.

Входящий `transfer` с точным присутствием полей доступен при Proton >=0.40 и
`ConnectionOptions(['capturePeer'=>true])`. Сохраняется performative первого
Transfer, без тела; поля имеют статусы absent/null/default/present и отдельный
default. На Proton 0.37 либо без захвата message-format отмечается unavailable:
публичный C API Proton его не раскрывает. Нет подстановки выдуманного wire-значения.
Известный ненулевой message-format отклоняется без ACCEPTED; неизвестные форматы
при отсутствии захвата не могут быть распознаны по одному телу сообщения.
Пределы захвата и недоступность raw-метаданных описаны также в [REMOTE.md](REMOTE.md).

Исходящий Delivery — независимый снимок конкретной отправки. Каждый `getMessage()`
возвращает рабочую копию, её изменение не меняет снимок; accept/reject/release для
исходящего Delivery запрещены. Снимки и последние метаданные доступны после закрытия
соединения. Входящий Delivery сохраняет прежнюю семантику общего Message и удержания
родителей. `Message::getDeliveryInfo()` возвращает последний сохранённый снимок;
для обновления ещё активной ручной доставки используйте `Delivery::getInfo()`.

## Совместимость и ограничения

Сигнатуры прежних методов сохранены. Их поддерживаемые значения по-прежнему
читаются прежним способом. Простые setters меняют только целевую секцию/поле,
остальные секции сохраняются побайтно. Старый getBody()/getBodyValue() не объединяет
многосекционное тело: требуется getSections(). Значения за пределами прежнего
представления (например, NUL в C-string property, сложные цепочки массивов)
читаются через типизированный API; совместимые getters могут бросить исключение.
При проверке входящего сообщения этот ограниченный legacy-view не используется.

Предел: 16 MiB кодированного сообщения, 4096 узлов вместе с descriptors секций,
глубина 16. Более строгие лимиты соединения (размер/число application-properties)
применяются дополнительно. Общие PHP-строки учитываются для каждого вхождения до
выделения полного дерева. Некорректные данные отклоняются до автоматического ACK.
Удерживаемые пользователем снимки требуют памяти пропорционально разным версиям
сообщений; неизменные байты разделяются через copy-on-write. `maxBufferedBytes`
ограничивает активные транспортные буферы, а не все сохранённые пользователем снимки.

Независимый Proton C-партнёр проверяет все типы, точные секции и байты в обоих
направлениях. Сетевой C-клиент отдельно проверяет три формы тела через Artemis,
Classic и Qpid. Брокеры могут изменять служебные поля: Artemis удалил исходные
delivery-annotations, Qpid изменил header; тело и его границы сохранились.
Облачная проверка Azure с независимым SDK, серверными annotations и lock metadata
исключена из этого выпуска по явному решению пользователя от 10 декабря 2026 года.
Финальный пункт плана закрыт отказом от проверки; облачная совместимость Azure
не подтверждена и не заявляется. Решение: [ACCEPTANCE.md](ACCEPTANCE.md).
