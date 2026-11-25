# php-artemis 0.2.0

Нативное синхронное расширение PHP для Apache ArtemisMQ по AMQP 1.0.
Реализация — C99; все исходники, комментарии и документация — UTF-8 без BOM.
Полные сигнатуры и русский справочник методов: [artemis.stub.php](artemis.stub.php).
Stub предназначен для IDE; не подключайте его вместе с расширением.

## Сборка

Нужны PHP 7.4 либо 8.0–8.5 с соответствующими заголовками, phpize/php-config,
Qpid Proton C **0.37+** (core, proactor, SASL и TLS), компилятор C99, make,
autoconf и pkg-config. Для Debian bookworm:

```sh
apt-get install build-essential autoconf pkg-config libqpid-proton11-dev
phpize
./configure --with-artemis --with-php-config=/path/to/php-config
make -j2
make install
```

Добавьте `extension=artemis.so` в php.ini CLI/FPM. Проверка: `php --ri artemis`.
Флаги: `-std=c99 -Wall -Wextra -Werror`. Нестандартный каталог Proton задаётся через
PKG_CONFIG_PATH и путь загрузчика библиотек. Proton 0.22 из bullseye не подходит.
Docker проверяет Proton 0.37.0 и отдельно 0.40.0 с закреплённым SHA-512 архива.

Windows: нужны [PHP SDK](https://github.com/php/php-sdk-binary-tools), современный
MSVC с `/std:c11`, Windows SDK, CMake, Python и Proton той же архитектуры.
Должны совпадать заголовки, PHP DLL, ZTS/NTS и debug/release. Для PEM-сертификатов
собирайте Proton с OpenSSL. Установите заголовки в `C:\proton\include`, библиотеки
qpid-proton-core.lib и qpid-proton-proactor.lib — в `C:\proton\lib`, скопируйте
расширение в ext\artemis дерева PHP и выполните в оболочке SDK:

```bat
buildconf
configure --disable-all --enable-cli --with-artemis=shared,C:\proton
nmake
```

Добавьте `extension=php_artemis.dll` в php.ini, DLL Proton и зависимостей — в путь
загрузчика. Применяются `/utf-8 /W4 /WX /std:c11`, код использует подмножество C99.
[Настройка SDK](https://wiki.php.net/internals/windows/stepbystepbuild_sdk_2).
Фактические результаты платформенных проверок приведены в [PLAN.md](PLAN.md).

Для проверенной сборки Proton 0.40.0 с OpenSSL/IOCP используйте сценарий ниже
из оболочки PHP SDK. Нужны архив `qpid-proton-0.40.0.tar.gz`, Python 3.9+,
CMake в PATH и каталог зависимостей SDK с include/lib для OpenSSL:

```powershell
./scripts/build-proton-windows.ps1 -Archive C:\downloads\qpid-proton-0.40.0.tar.gz `
    -DepsRoot C:\php-sdk\deps -PythonExecutable C:\Python313\python.exe `
    -WorkRoot C:\build\artemis-proton
```

Сценарий проверяет закреплённый SHA-512, распаковывает исходники, применяет
[исправления Proton для Windows](scripts/patch-proton-windows.ps1) и устанавливает
библиотеки в `C:\build\artemis-proton\proton`. Исправляются сигнатура callback
InitOnce и порядок завершения IOCP относительно освобождения блокировок.
Без этих исправлений результаты Windows-проверки ниже не воспроизводятся.
config.w32 отклоняет заголовки Proton старше 0.37.

Для сборки и PHPT всей Windows-матрицы задайте ARTEMIS_HOST/PORT/USER/PASSWORD
для доступного тестового брокера и запустите:

```powershell
./scripts/test-windows.ps1 -SdkRoot C:\php-sdk `
    -SourceRoot C:\src\php -ProtonRoot C:\build\artemis-proton\proton `
    -DepsRoot C:\php-sdk\deps
```

SourceRoot должен содержать отдельные деревья `php-7.4.33`, `php-8.0.30`,
`php-8.1.34`, `php-8.2.34`, `php-8.3.36`, `php-8.4.26`, `php-8.5.12`.
Для одной версии передайте `-Versions 8.5`. Сценарий использует cl/nmake,
собирает C-партнёра и TLS-сертификаты; sh/openssl доступны в окружении SDK.
Журналы и хеши сохраняются в `.codex/results/windows`.

## Подключение и подтверждение после обработки

```php
<?php
$options = new Artemis\ConnectionOptions([
    'tls' => true,
    'caFile' => '/etc/ssl/artemis-ca.pem',
    'peerName' => 'mq.example.net',
    'prefetch' => 16,
    'maxUnsettled' => 32,
]);
$c = new Artemis\Connection(5000, $options);
$c->open('mq.example.net', 5671, 'application', getenv('MQ_PASSWORD'));
$s = $c->createSession();
$r = $s->createReceiver('orders');
$w = $s->createSender('orders');
$m = (new Artemis\Message("Привет\0AMQP"))
    ->setProperties(['source' => 'php', 'attempt' => 1])
    ->setHeaders(['durable' => true, 'priority' => 4, 'ttl' => 60000])
    ->setMessageIdValue(new Artemis\AmqpValue('uuid', '00112233-4455-6677-8899-aabbccddeeff'));
try {
    $w->send($m);
    $d = $r->receiveDelivery(3000);
    if ($d !== null) {
        processOrder($d->getMessage());
        $d->accept();
    }
} finally {
    $c->close();
}
```

processOrder — функция приложения. `release()` возвращает доставку для повторной
обработки, `reject()` отклоняет согласно политике брокера. Повтор того же settlement
идемпотентен, изменение исхода вызывает исключение. Деструктор неподтверждённой
Delivery выполняет release, если транспорт существует. После закрытия родителя
settlement запрещён, getMessage остаётся доступен. Дочерние объекты удерживают родителей.

`receive()` сохраняет автоматический режим: Message или null при таймауте,
подтверждение **до бизнес-обработки**. Неподдерживаемые тела, свойства и annotations
отклоняются до ACCEPTED. Для map/list и контроля подтверждения нужен receiveDelivery.
Подтверждения отправляются при следующем проходе сетевого цикла: вызывайте poll
либо завершайте соединение явным close. Возможна повторная доставка;
exactly-once бизнес-операций не обещается.

## Настройки и миграция с 0.1

Конструктор: `Connection(int $timeoutMs = 5000, ?ConnectionOptions $options = null)`.
Таймаут операции — 1–2147483647 мс. Настройки копируются; неизвестные имена и
неверные типы отклоняются.

| Настройка | По умолчанию | Назначение / диапазон |
| --- | --- | --- |
| tls | false | TLS с обязательной проверкой CA и имени |
| caFile | системный CA | Доверенные CA |
| peerName | host из open | Проверяемое имя сервера |
| certFile, keyFile, keyPassword | не заданы | Клиентский сертификат/ключ mTLS |
| allowInsecureAuth | false | Явно разрешить PLAIN по открытому TCP |
| idleTimeoutMs | 30000 | AMQP idle timeout, 0 отключает локальное ограничение |
| maxMessageBytes | 16777216 | Размер кодированного сообщения, 1–16 МиБ |
| maxProperties | 1024 | Лимит получаемых application-properties, 1–16384 |
| prefetch | 1 | Кредит, 1–16384, ограничен свободным maxUnsettled |
| maxUnsettled | 128 | Неподтверждённые доставки / окно отправки, 1–16384 |
| maxBufferedBytes | 33554432 | Буферы активного sendBatch, 1–64 МиБ |
| routingType | queue | Capability queue (ANYCAST) или topic (MULTICAST) |

Параметры сертификатов и peerName требуют tls=true; certFile/keyFile задаются вместе.
Обход проверки CA/имени не предусмотрен. Без логина используется ANONYMOUS.
**Изменение 0.2:** PLAIN без TLS теперь отклоняется. Для изолированной тестовой сети:

```php
$c = new Artemis\Connection(5000, new Artemis\ConnectionOptions(['allowInsecureAuth' => true]));
$c->open('broker', 5672, 'artemis', 'artemis');
```

Рабочие подключения переводите на TLS. По умолчанию запрашивается queue capability;
для topic выбирайте настройку явно. Долговечность адресов/очередей задаётся в брокере.

## Отправка и ошибки

send ждёт ACCEPTED; промежуточный RECEIVED не завершает отправку.
REJECTED/RELEASED/MODIFIED вызывают DeliveryException, сохраняя исправное соединение.
Таймаут кредита до начала передачи также сохраняет соединение. Если передача
началась, а окончательный исход неизвестен, соединение становится непригодным.
Retry отсутствует: другая сторона могла уже обработать сообщение.

`sendBatch(array $messages)` принимает до 1024 Message и возвращает результаты в
порядке входа: `['outcome' => 'accepted', 'conditionName' => null]`. Исходы:
accepted/rejected/released/modified/unknown/not_sent. Локальная ошибка кодирования
или размера: not_sent и local:invalid-message. При разрыве/таймауте исключение
содержит частичные results. Повтор требует собственной политики идемпотентности.

Общий предок Artemis\Exception: ConnectionException, LinkException, DeliveryException,
TimeoutException. Сетевые исключения содержат phase, conditionName, remoteDescription,
outcome (числовой AMQP descriptor: ACCEPTED=0x24, REJECTED=0x25, RELEASED=0x26,
MODIFIED=0x27; 0 — не определён), outcomeUnknown и results для пакета.
Локальная валидация может оставлять дополнительные поля значениями по умолчанию.
Ошибка отдельного endpoint не уничтожает остальные. Явный close сообщает таймаут
исключением и освобождает транспорт; деструктор не ждёт и не бросает исключений.

## Сообщения и типы

- Message/setBody/getBody работают с точными байтами DATA либо строковым VALUE.
  setBodyValue/getBodyValue — scalar, PHP list или map со строковыми ключами;
  пустой PHP-массив кодируется как list.
- AmqpValue поддерживает ulong (десятичная строка вплоть до 18446744073709551615),
  uuid (канонический текст), binary (любые байты), string (UTF-8).
  set/getMessageIdValue и set/getCorrelationIdValue сохраняют эти типы без потерь.
  Прежние строковые методы сохранены и отклоняют идентификатор другого типа.
- PHP string в значениях — UTF-8; произвольные байты задаются AmqpValue('binary', $bytes).
  Бинарное тело setBody не проверяется как UTF-8. Вмещающиеся в PHP int числа читаются
  как int, больший ulong — AmqpValue. Малые ulong обычных свойств/тела могут читаться
  как int: ширина числового wire-типа не сохраняется. Типизированные ID сохраняют ulong.
- set/getProperties — строковые ключи, скаляры/AmqpValue, без вложенных массивов;
  установка ограничена 1024 свойствами. Заголовки: durable, priority, ttl.
  Стандартные свойства: subject, contentType, address, replyTo, идентификаторы.
- set/getAnnotations — message-annotations с ASCII symbol ключами и вложенными
  значениями. getDeliveryCount/isRedelivered используют заголовок брокера.
- toEncoded / Message::fromEncoded дают полный AMQP wire-формат. До Proton decode
  проверяются границы, UTF-8, глубина ≤16, сложность ≤4096 узлов, размер ≤16 МиБ.
  AMQP arrays и многосекционные тела не поддерживаются; decimal/timestamp/char
  не представлены в PHP. Ручной режим позволяет исследовать wire и решить судьбу
  сообщения без автоматического ACCEPTED.

## Сетевой цикл и ограничения

Один proactor на соединение, без скрытого потока, обращающегося к Zend.
`poll(int $timeoutMs = 0): bool` обслуживает события/heartbeat; ноль — ограниченный
неблокирующий проход, true означает активность. Между длительными операциями приложения
вызывайте poll чаще согласованного idle timeout. isOpen показывает локальное состояние;
poll/следующая операция обнаруживает обрыв. DNS зависит от системного resolver.

Connection одноразовый после сетевой попытки; для восстановления создайте новый.
Клонирование, сериализация и наследование запрещены. В PHP 8.2+ запрещены динамические
свойства. Persistent connections, failover, транзакции, WebSocket и event loop — задачи Д8.

## Проверки без локального PHP

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File scripts/test-matrix.ps1
powershell -NoProfile -ExecutionPolicy Bypass -File scripts/test-matrix.ps1 -DebugBuild
powershell -NoProfile -ExecutionPolicy Bypass -File scripts/test-matrix.ps1 -Versions 8.5 -DebugBuild -Zts
powershell -NoProfile -ExecutionPolicy Bypass -File scripts/test-matrix.ps1 -Versions 8.3 -DebugBuild -Sanitizers address,undefined
powershell -NoProfile -ExecutionPolicy Bypass -File scripts/test-matrix.ps1 -Versions 8.5 -DebugBuild -Valgrind
powershell -NoProfile -ExecutionPolicy Bypass -File scripts/test-matrix.ps1 -Versions 8.5 -DebugBuild -ProtonVersion 0.40.0
```

После сборки release-образа PHP 8.5 настоящий Artemis TLS/mTLS проверяется
командой `powershell -NoProfile -ExecutionPolicy Bypass -File scripts/test-tls-broker.ps1`.
Она создаёт отдельную сеть и тестовые сертификаты, проверяет обмен и отрицательные
подключения, затем удаляет тестовый брокер. Счётчики этой проверки отделены от PHPT.

PHP и брокер Artemis 2.44.0 закреплены digest. Каждая конфигурация PHP собирается
независимо; проверяются PHP_DEBUG/PHP_ZTS, source/artifact SHA-256, версия Proton,
загруженные библиотеки и соответствие stub/native API. Полная release/debug-матрица
и проверки памяти: `.github/workflows/verify.yml`. FAIL/WARN/LEAK, неожиданный SKIP
и неполный отчёт останавливают проверку. Артефакты: `.codex/results/upgrade`.

Для одного прогона: `docker compose -p php-artemis up -d --wait broker`,
`docker compose -p php-artemis run --build --rm test`, затем
`docker compose -p php-artemis down -v`. Порты брокера не публикуются.
Готовность проверяется TCP и реальным AMQP-подключением с аутентификацией.
В собранном Unix-окружении запустите scripts/run-tests.sh с SOURCE_DIR, PHP_BIN,
ARTEMIS_EXTENSION, PHP_TEST_RUNNER и переменными ARTEMIS_HOST/PORT/USER/PASSWORD.
Офлайн-режим разрешается явно через ARTEMIS_TEST_OFFLINE=1.
Управляемый C-партнёр проверяет протокольные ошибки, TLS/mTLS и независимый обмен типами.
scripts/fuzz.sh запускает 100000 детерминированных мутаций под ASan/UBSan.
Проверка UTF-8: scripts/check-encoding.ps1.

Модули: artemis.c — регистрация; src/artemis_objects.c — владение/GC;
artemis_transport.c — proactor; artemis_bindings.c — транспортный PHP API;
artemis_message.c — кодек; artemis_values.c — типы/опции/совместимость;
artemis_wire.c — независимая C99-проверка wire.
Результаты: [PLAN.md](PLAN.md), [матрица и границы проверки](TESTING.md),
[измерения](benchmarks/README.md).
