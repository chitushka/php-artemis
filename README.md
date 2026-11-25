# php-artemis

Нативное расширение PHP для Apache ArtemisMQ по AMQP 1.0, написанное на C99.
Предоставляет классы `Artemis\Connection`, `Session`, `Sender`, `Receiver`, `Message`,
а также исключения `Artemis\Exception` и `Artemis\TimeoutException`.
Исходники, комментарии и документация записаны в UTF-8 без BOM.

## Зависимости

- PHP 7.4 либо 8.0–8.5; заголовки, phpize и php-config именно собираемой версии.
- Apache Qpid Proton C **0.37+**, библиотеки core и proactor с поддержкой SASL.
- Unix: компилятор C99, make, autoconf, pkg-config.
- Windows: PHP SDK, совместимый с выбранной сборкой PHP компилятор MSVC
  с поддержкой `/std:c11` и `/utf-8`,
  библиотеки и DLL Proton соответствующей архитектуры.

Официальная документация: [Proton C API](https://qpid.apache.org/releases/qpid-proton-0.38.0/proton/c/api/index.html),
[Docker ArtemisMQ](https://artemis.apache.org/components/artemis/documentation/latest/docker.html).

## Unix

Для Debian bookworm/trixie:

```sh
apt-get install build-essential autoconf pkg-config libqpid-proton11-dev
phpize
./configure --with-artemis --with-php-config=/path/to/php-config
make -j2
make install
```

Добавьте `extension=artemis.so` в php.ini нужного CLI/FPM и перезапустите FPM.
Проверка: `php --ri artemis`. Расширение всегда собирается с
`-std=c99 -Wall -Wextra -Werror`. Для Proton в нестандартном каталоге задайте
`PKG_CONFIG_PATH=/prefix/lib/pkgconfig` и путь загрузки shared libraries.
Старый пакет Proton 0.22 в Debian bullseye не подходит; Dockerfile собирает Proton 0.40
из официального архива с проверкой SHA-512.

## Windows

1. Подготовьте PHP SDK и исходники той же версии PHP; должны совпадать x64/x86,
   ZTS/NTS, debug/release и ABI компилятора.
2. Соберите Qpid Proton C 0.37+ через CMake с proactor и SASL. Поместите
   `proton/*.h` в `C:\proton\include`, а `qpid-proton-core.lib` и
   `qpid-proton-proactor.lib` в `C:\proton\lib`.
3. Скопируйте расширение в `ext\artemis` дерева PHP и выполните из оболочки SDK:

```bat
buildconf
configure --enable-cli --with-artemis=shared,C:\proton
nmake
```

Для внешнего расширения PHP SDK также позволяет применять `--add-modules-dir`.
Выбирайте shared-сборку расширения в конфигурации SDK; `--with-artemis` — основной
флаг данного модуля. Поместите `php_artemis.dll` в каталог расширений,
DLL Proton и их зависимости — в доступный загрузчику каталог; добавьте
`extension=php_artemis.dll` в php.ini. Используется `/utf-8 /W4 /WX` и C99-совместимое
подмножество режима C11 MSVC. Фактическая проверка Windows требует отдельного SDK;
Linux Docker её не заменяет.

## Пример

```php
<?php
$connection = new Artemis\Connection(5000);
$connection->open('localhost', 5672, 'artemis', 'artemis');
$session = $connection->createSession();
$receiver = $session->createReceiver('example');
$sender = $session->createSender('example');

$message = (new Artemis\Message("Привет\0AMQP"))
    ->setProperties(['source' => 'php', 'attempt' => 1])
    ->setHeaders(['durable' => true, 'priority' => 4, 'ttl' => 60000])
    ->setSubject('пример')
    ->setContentType('application/octet-stream')
    ->setMessageId('request-1');

try {
    $sender->send($message);
    $reply = $receiver->receive(3000);
    if ($reply !== null) {
        var_dump($reply->getBody(), $reply->getProperties(), $reply->getHeaders());
    }
} catch (Artemis\Exception $error) {
    echo $error->getMessage(), PHP_EOL;
} finally {
    $connection->close();
}
```

Полные сигнатуры и русские PHPDoc для каждого метода: [artemis.stub.php](artemis.stub.php).
Stub предназначен для IDE и генерации справочника; загружать его при включённом модуле нельзя.

## Семантика и ограничения

- Синхронные операции; один proactor на соединение. Фонового цикла событий нет.
  Серверные события и heartbeat обрабатываются во время сетевых операций.
  Не оставляйте активное соединение без операций надолго; локальный idle timeout — 30 секунд.
- `Connection` одноразовый, включая неудавшуюся сетевую попытку. Для переподключения
  создайте новый объект. `close()` идемпотентен. Деструктор освобождает ресурсы без ожидания.
  Сессии и каналы удерживают родителей; закрытие родителя запрещает работу потомков.
- Отправка ждёт `ACCEPTED`. При ошибке/таймауте отправки соединение закрывается;
  результат доставки при таймауте неизвестен. Автоматических повторов нет.
- `receive()` возвращает `null` при таймауте; получатель сохраняет частично принятые
  байты для следующего вызова. Принятые сообщения подтверждаются после декодирования,
  до передачи приложению; ручных ack/nack и транзакций нет.
  Подтверждения и закрытия каналов передаются при следующем проходе сетевого цикла.
  Завершайте работу через `Connection::close()`: немедленное уничтожение соединения
  может прервать передачу последнего подтверждения и привести к повторной доставке.
- Тело — бинарная строка AMQP DATA либо строковое AMQP VALUE при чтении.
  Карты, последовательности и многосекционные тела не поддерживаются. Максимальный
  размер кодированного сообщения — 16 МиБ. Application-properties имеют непустые
  строковые ключи и значения string/int/float/bool/null; вложенные массивы запрещены.
  Значения AMQP integer вне диапазона PHP int отклоняются исключением.
- Стандартные свойства: subject, content-type, строковые message-id/correlation-id.
  Заголовки: durable, priority, ttl. TTL при чтении может быть уменьшен брокером.
  Сериализация, клонирование и наследование нативных классов запрещены.
- Подключение TCP, SASL PLAIN/ANONYMOUS. TLS, WebSocket, failover и persistent connections
  пока не реализованы. PLAIN передаёт пароль по незашифрованному TCP; используйте доверенную
  сеть или внешний TLS-туннель. Адреса очередей и права доступа настраиваются в ArtemisMQ.
- `isOpen()` проверяет локальное состояние; обрыв сети обнаруживается следующей операцией.
  DNS-разрешение зависит от системного resolver и может иметь собственный предел ожидания.

## Тестирование без локального PHP

Docker Compose запускает отдельный брокер с обязательной аутентификацией, без публикации
портов на хост. Образ брокера зафиксирован: `apache/activemq-artemis:2.44.0-alpine`.

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File scripts/test-matrix.ps1
powershell -NoProfile -ExecutionPolicy Bypass -File scripts/test-matrix.ps1 -DebugBuild
powershell -NoProfile -ExecutionPolicy Bypass -File scripts/test-matrix.ps1 -Versions 8.3 -DebugBuild -Valgrind
```

Скрипт независимо собирает PHP 7.4–8.5 и модуль с заголовками выбранной версии,
проверяет код возврата PHPT и сохраняет журналы UTF-8 в `.codex/results`.
Debug-вариант собирает сам PHP с `--enable-debug`, затем модуль его собственным phpize.
Для использования конкретного официального образа с исходниками задайте, например,
`-Versions 8.1 -PhpImage php:8.1.34-fpm-bookworm -DebugBuild`. Вариант CLI/FPM/ZTS
исходного образа не меняет настройки нового debug PHP; скрипт проверяет его версию
перед запуском PHPT. `PhpImage` применяется только вместе с одной версией.
Valgrind запускается с `USE_ZEND_ALLOC=0`; обычная debug-проверка использует Zend MM.
После работы удаляются только контейнеры, сеть и тома собственного Compose-проекта.
Для одного прогона в любой ОС:

```sh
docker compose -p php-artemis up -d --wait broker
docker compose -p php-artemis build test
docker compose -p php-artemis run --rm test
docker compose -p php-artemis down -v
```

В установленном Unix-окружении: `NO_INTERACTION=1 REPORT_EXIT_STATUS=1 make test`.
Интеграционные PHPT требуют переменных `ARTEMIS_HOST`, `ARTEMIS_PORT`,
`ARTEMIS_USER`, `ARTEMIS_PASSWORD`; без хоста они отмечаются как SKIP.
Тест учётных данных предполагает, что анонимный вход запрещён.

Проверено 2026-11-25: debug-матрица PHP 7.4–8.5 — **100 PASS, 5 ожидаемых SKIP,
0 FAIL**. Valgrind на PHP 7.4/8.3 не выявил ошибок и утечек; UBSan на PHP 8.3
не выявил неопределённого поведения в проверенных сценариях. Точные версии и
результаты приведены в [PLAN.md](PLAN.md), журналы сохранены в `.codex/results`.
Фактическая Windows-сборка не проверена.
