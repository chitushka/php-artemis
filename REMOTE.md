# Удалённые данные AMQP — Д10

`Connection::getRemoteInfo()`, `Session::getRemoteInfo()`, `Sender::getRemoteInfo()`
и `Receiver::getRemoteInfo()` возвращают независимые PHP-массивы без сетевого ожидания.
Снимок обновляется после обработанных сетевых событий и при чтении; для новых событий
нужно выполнять обычные операции либо `Connection::poll()`. Административные настройки
брокера в этот API не входят: они относятся к Д11.

```php
$options = new Artemis\ConnectionOptions([
    'capturePeer' => true,
    'tls' => true,
    'peerName' => 'broker.example.org',
]);
$connection = new Artemis\Connection(5000, $options);
$connection->open('broker.example.org', 5671, 'user', 'password');
$remote = $connection->getRemoteInfo();
$properties = $remote['open']['fields']['properties'];
```

## Источник и точность

По умолчанию `capturePeer=false`. Возвращаются доступные публичные геттеры Proton.
`status=available, source=proton` означает значение геттера; присутствие поля в кадре
неизвестно, поскольку Proton может подставить default или преобразовать C-строку.
Для недоступных полей нельзя считать `value=null` полученным от брокера null.

Точное присутствие и исходные типы требуют **Proton 0.40+** и `capturePeer=true`.
На 0.37 сохраняется обычный обмен и чтение публичных геттеров, но `capture=unsupported`:
эта версия не выдаёт входящий RAW и скрывает часть Begin/Attach/Flow. Обновление Proton
не требует изменения PHP-кода. Сборка и фактические проверки выполнены на 0.37.0/0.40.0;
для неизвестного формата logger данные не объявляются точными.

Прототип сравнил публичные геттеры, FRAME logger и RAW logger. FRAME logger ограничивает
длину текста и не является форматом данных. RAW logger 0.37 выдаёт только исходящие
байты в ограниченном текстовом представлении. RAW logger 0.40 выдаёт входящие кадры
полностью, по 16 байт на строку. Используется публичный `pn_logger_set_log_sink()`;
приватные структуры Proton, перехват TLS и отключение проверки сертификата не нужны.
Источник проверен по [Proton 0.37 framing.c](https://github.com/apache/qpid-proton/blob/0.37.0/c/src/core/framing.c)
и [Proton 0.40 framing.c](https://github.com/apache/qpid-proton/blob/0.40.0/c/src/core/framing.c).

| Состояние `capture` | Значение |
| --- | --- |
| disabled | Захват не запрошен; доступны публичные геттеры. |
| unsupported | Запрошен захват на Proton без входящего RAW. |
| pending | Входящий Open ещё не захвачен. |
| wire | Используется исходное двоичное представление входящих performative. |
| limited | Достигнут предел памяти/сложности либо формат logger не распознан. |
| unavailable | Соединение ещё не дало данных для снимка. |

`captureReason` поясняет причину. Для каждого performative публикуются `source`,
`reason`, `fields`, `extra`, а при успешном захвате также `encoded`, `revision`,
`channel`, `observedAtMs`. `encoded` содержит исходный described value performative
без заголовка кадра; `channel` берётся из заголовка. `observedAtMs` — локальные
монотонные миллисекунды Proton, **не UTC**. Ревизия принадлежит физическому соединению.

| Статус поля | Значение |
| --- | --- |
| present | Значение передано в кадре; источник wire. |
| null | Передан явный AMQP null. Для поля с default отдельно дано `effective`. |
| absent | Поля нет в переданном списке. |
| default | Поля нет; `value` — default стандарта, источник amqp-default. |
| available | Доступен результат публичного геттера, присутствие неизвестно. |
| unavailable | Значение неизвестно; причина указана у performative. |

Пустая строка/карта/список остаются `present`. Явный null не заменяется default.
Подразумеваемые значения опубликованы для max-frame-size/channel-max, handle-max,
settlement и булевых полей с нормативным default. Отсутствие других полей не
подменяется нулём. Позиции внутри вложенных source/target определяются длиной списка:
отсутствие позиции отличается от элемента `type=null`.

## Каталог полей

Типы и порядок соответствуют [OASIS AMQP Transport](https://docs.oasis-open.org/amqp/core/v1.0/os/amqp-core-transport-v1.0-os.html).
Во всех строках режим RAW 0.40 сохраняет присутствие, тип и точное значение.
Возможности публичных геттеров указаны для 0.37 и 0.40, если не оговорено иное.

| Performative / поля | Типы | Публичный API и ограничения |
| --- | --- | --- |
| Open: container-id, hostname | string | pn_connection_remote_container/hostname; C-строки, присутствие неизвестно. |
| Open: max-frame-size, channel-max, idle-time-out | uint, ushort, uint | pn_transport_get_remote_max_frame, pn_transport_remote_channel_max, pn_transport_get_remote_idle_timeout; defaults могут быть подставлены. |
| Open: outgoing-locales, incoming-locales | array(symbol) | Геттеров нет; требуется RAW 0.40. |
| Open: offered-capabilities, desired-capabilities, properties | array(symbol), array(symbol), map | pn_connection_remote_*; дерево значений доступно, null/отсутствие может быть потеряно. |
| Begin: remote-channel, next-outgoing-id, incoming-window, outgoing-window, handle-max | ushort, uint, uint, uint, uint | Полного снимка входящего Begin нет; требуется RAW. remote_incoming_window в 0.40 — текущее вычисленное окно, а не исходный Begin. |
| Begin: offered-capabilities, desired-capabilities, properties | array(symbol), array(symbol), map | Требуется RAW. |
| Attach: name, handle, role | string, uint, bool | Исходный удалённый handle и присутствие доступны через RAW. |
| Attach: snd-settle-mode, rcv-settle-mode, max-message-size | ubyte, ubyte, ulong | pn_link_remote_*; значения могут содержать defaults. |
| Attach: source, target | described source/target | pn_link_remote_source/target; отдельные геттеры теряют присутствие/defaults. Точный вложенный список — RAW. |
| Attach: unsettled, incomplete-unsettled, initial-delivery-count | map, bool, uint | Исходные поля — RAW. |
| Attach: offered-capabilities, desired-capabilities, properties | array(symbol), array(symbol), map | pn_link_remote_properties читает свойства; остальные исходные поля — RAW. |
| Flow: next-incoming-id, incoming-window, next-outgoing-id, outgoing-window | uint | Точный последний входящий Flow — RAW. |
| Flow: handle, delivery-count, link-credit, available, drain, echo, properties | uint, uint, uint, uint, bool, bool, map | RAW; pn_link_remote_credit и local credit являются вычисленными значениями. |
| Detach: handle, closed, error | uint, bool, described error | Полный Detach — RAW; условие также доступно через pn_link_remote_condition. |
| End, Close: error | described error | RAW и pn_session/connection_remote_condition. |
| Error: condition, description, info | symbol, string, map | pn_condition_*; C-строки могут терять NUL, RAW сохраняет исходные поля. |

`proton-source`/`proton-target` публикуют доступные геттеры терминусов: address,
durable, expiry-policy, timeout, dynamic, dynamic-node-properties, capabilities,
outcomes; для source также distribution-mode и filter. Это результаты Proton с
неизвестным присутствием, они не заменяют исходные `attach.fields.source/target`.
`computed` отдельно помечен `source=proton-computed` и содержит текущие local-credit
и remote-credit. Session.flow содержит последний Flow этой сессии, в том числе Flow
канала; Sender/Receiver.flow относится к своему удалённому handle.

Вложенный source: address, durable, expiry-policy, timeout, dynamic,
dynamic-node-properties, distribution-mode, filter, default-outcome, outcomes,
capabilities. Target: первые шесть полей source, затем capabilities. Вложенный
described value сохраняет descriptor и исходный список; новые поля — по исходным позициям.

## Типизированные значения

Каждый узел имеет `type` и `value`. Числа фиксированной ширины, char и timestamp
представлены десятичными строками, включая полный ulong и long. Bool остаётся bool,
null — null, string/symbol/binary — строки с точными байтами. UUID и decimal128 —
16 байт. Float/double и decimal32/64 представлены hex-битами фиксированной ширины:
это сохраняет NaN, знак нуля и десятичные форматы без преобразования через PHP float.
Для точных исходных кодов размера/конструкторов доступен `encoded` performative.

List — массив узлов. Map — массив пар `[типизированный ключ, типизированное значение]`,
поэтому ключи symbol/string/binary/число не смешиваются. Described — два узла
`[descriptor, value]`. Array имеет `elementType`, `described` и массив элементов;
для described array общий descriptor хранится отдельно в `descriptor`.
Неизвестные свойства и дополнительные позиции performative не отбрасываются.

## Транспорт, безопасность и срок жизни

Connection.transport содержит механизм SASL, authenticated, encrypted, согласованные
tls-protocol/tls-cipher и условие транспорта. TCP/TLS использует геттеры Proton;
для WSS криптопараметры читаются из PHP stream crypto metadata с источником php-stream.
Hostname Open и имя проверки TLS независимы. Ошибки CA/имени/срока продолжают
отклонять соединение. Значения из конфигурации не выдаются за согласованный TLS cipher.

Удерживаемый PHP-снимок не изменяется после poll или изменения другого снимка.
После закрытия сохраняются последние наблюдаемые данные. Recreate/failover создают
новые снимки на новом соединении. При повторной аренде пула данные нового wrapper
не изменяют старый; Open относится к фактически переиспользованному соединению.
Callback logger использует только C-память, без zval/Zend и нового фонового потока.
Нативные записи удаляются вместе с endpoint, observer — вместе с транспортом/пулом.

Захват явно включается из-за расходов RAW logger. Не сохраняются SASL и TRANSFER;
последние отбрасываются до чтения тела. Ограничения: 64 KiB на управляющий кадр,
8 MiB нативных сохранённых метаданных на соединение, 1024 активных записи endpoint,
4096 узлов и глубина 24 до декодирования. PHP-массивы снимков занимают дополнительную
память. При превышении/ошибке формата источник становится unavailable/limited;
работа AMQP продолжается, неподтверждённые значения не изобретаются.

Проверки и фактическая матрица приведены в [TESTING.md](TESTING.md).
