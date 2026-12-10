# Воспроизведение приёмки Д13

Фактические результаты и пределы подтверждённой совместимости — в [TESTING.md](TESTING.md).
Д1–Д13 завершены. Последний предрелизный вопрос закрыт 10 декабря 2026 года:
пользователь выбрал «Отказаться от облачной проверки и зафиксировать ограничение
выпуска». Облачная совместимость Microsoft Azure Service Bus не подтверждена
и не заявляется для этого выпуска. Это явное исключение из облачных требований
AGENTS.md §§1.5–1.6 и 6.1; полная приёмка этих требований не заявляется.

Машинная запись решения: [tests/results/release-decision.json](tests/results/release-decision.json).
Исторический [отчёт Д13](tests/results/d13.json) сохраняется без изменения:
его запись о переносе Azure отражает состояние на 6 декабря 2026 года.

Выпуск не подтверждает облачные TCP/TLS/WSS, SAS/Entra ID и обновление CBS,
роли Send/Listen, ошибочные токены/audience, восстановление авторизации,
истечение Peek-Lock и разрыв при settlement, реальные ARM/RBAC/Monitor,
межклиентский обмен с Azure SDK, серверные annotations и lock metadata.
Эмулятор подтверждает только локальный TCP/PLAIN; CBS и ARM/Monitor проверены
управляемыми партнёрами. Исключённые сценарии не входят в PASS/SKIP.
Для будущего заявления облачной совместимости потребуется отдельная приёмка.

## Источники данных и единый формат

| Данные | API | Источник и ограничения |
|---|---|---|
| Open/Begin/Attach/Flow и закрытие | getRemoteInfo у Connection/Session/Sender/Receiver | Proton API; точное присутствие полей — raw-кадры при capturePeer и Proton 0.40+ |
| Каталог ресурсов, типы атрибутов, настройки и состояние | Management | Документированный management API брокера с предоставленными правами |
| Все секции сообщения | Message::getSections/getSection | Сохранённые сетевые байты либо текущее исходящее сообщение |
| Оригинал и конкретная отправка | getReceivedEncoded, Sender::getLastDelivery, Operation::getDelivery | Неизменные байты приёма и независимый снимок подготовки отправки |
| Tag, формат и settlement/outcome | Delivery::getInfo, Message::getDeliveryInfo | Доступное состояние Proton; raw Transfer при включённом захвате |

AMQP-данные используют один формат `type/value`: целые — десятичные строки,
float/decimal — точные биты, карты — списки пар типизированных ключей и значений.
У массива общий конструктор хранится отдельно. Между удалёнными свойствами и
Message не требуется преобразования модели; PHPT 218 проверяет их совместимость.
Справочники: [REMOTE.md](REMOTE.md), [MESSAGES.md](MESSAGES.md).
Management использует отдельную точную модель JSON, поскольку HTTP API публикует
JSON и собственные каталоги типов: [MANAGEMENT.md](MANAGEMENT.md).

Отсутствующее поле, явный null, пустое значение и default различаются. Скрытые
Proton поля имеют unavailable; не следует подставлять локально запрошенное значение
вместо реально полученного. Management отдельно сообщает missing, unsupported,
forbidden, unavailable, transport_error, timeout, invalid_response и limit_exceeded;
частичный результат сохраняет статус каждого атрибута. Недоступность HTTP management
не мешает AMQP-обмену. Обновление снимка удалённых кадров требует сетевого poll.

## Профили брокеров

Внешний TCP host, peerName сертификата и AMQP hostname задаются независимо.
Используйте нейтральный routingType, если клиент не должен запрашивать queue/topic
capability. Все адреса ниже относятся к изолированному стенду, а не являются
универсальными адресами для любой установки брокера.

| Брокер | Hostname / очередь | Проверенная аутентификация | Management |
|---|---|---|---|
| Artemis 2.44.0 | broker / d9 | TLS 5671 + PLAIN artemis/artemis | Jolokia `/console/jolokia`, provider artemis |
| ActiveMQ Classic 6.1.8 | d9 / queue://d9 | TLS 5671 + PLAIN test/test; TCP 5672 + ANONYMOUS | Jolokia `/api/jolokia`, provider activemq-classic |
| Qpid Broker-J 10.0.1 | d9 / d9 | TLS 5671 + PLAIN test/test; TCP 5673 + ANONYMOUS | HTTP 8080, provider qpid |
| RabbitMQ 4.3 | vhost:d9 / /queues/d9 | TLS 5671 + PLAIN test/test и EXTERNAL с клиентским сертификатом | В обязательные встроенные management-адаптеры не входит; применяется ManagementAdapter |
| Service Bus emulator 1.1.2 | servicebus / d9; d9-topic → d9-topic/Subscriptions/d9-subscription | Локальный TCP/PLAIN с ключом эмулятора | Не считается облачным ARM/Monitor |

Публичные тестовые пароли и сертификаты предназначены для этого стенда. Для TLS
задайте доверенный CA и peerName=localhost; EXTERNAL дополнительно требует certFile
и keyFile. В Qpid тестовая ACL явно разрешает AMQP пользователю ANONYMOUS и запрещает
ему management. Это имя principal определено [документацией Qpid](https://qpid.apache.org/releases/qpid-broker-j-9.0.0/book/Java-Broker-Security.html).
Reader/denied-проверки management сохранены отдельно. Права и имена ресурсов
рабочей установки должны браться из её конфигурации и каталога.

## Стенд и запуск матрицы

Команды выполняются из корня репозитория. Digest брокеров и PHP-образов закреплены
в `docker/compose.brokers.yaml` и `docker/php-images.json`. Среды PHP собираются
независимо с заголовками своей версии; расширение использует C99 и строгие warnings.
На Windows PHP SDK и Proton подготавливаются по инструкции [README.md](README.md).

```powershell
docker compose -p artemis-d13 -f docker/compose.brokers.yaml -f docker/compose.management.yaml -f docker/compose.acceptance.yaml up -d --wait artemis classic qpid rabbitmq
docker cp artemis-d13-artemis-1:/fixtures .codex/results/d13/fixtures
./scripts/test-acceptance.ps1
./scripts/test-acceptance-windows.ps1
```

`compose.acceptance.yaml` публикует только loopback-порты для Windows-проверок.
Обычный базовый профиль их не публикует. Матрица использует проверенные локальные
образы `php-artemis-verify:<version>-release-system`, debug-образы
`php-artemis-debug:<version>` и варианты ZTS/sanitizers/Proton из
`scripts/test-acceptance.ps1`. Недостающие verify-образы создайте через
`scripts/test-matrix.ps1` с соответствующим DebugBuild/Zts/Sanitizers/ProtonVersion;
образы служат инструментарием, расширение всегда пересобирается из рабочей копии.
Параметр Names позволяет повторить выбранную Linux-конфигурацию.
Для используемых debug-образов с префиксом /opt/php-debug создайте отдельные
целевые образы debug (до запуска стендов):

```powershell
$images = Get-Content -Raw docker/php-images.json | ConvertFrom-Json
foreach ($version in @('7.4','8.0','8.1','8.2','8.3','8.4','8.5')) {
    docker build --target debug --build-arg "PHP_IMAGE=$($images.$version)" -t "php-artemis-debug:$version" -f docker/Dockerfile .
    if ($LASTEXITCODE -ne 0) { throw "Debug image failed: $version" }
}
```

PHPT 122 обязателен при ARTEMIS_BROKER_MATRIX=1. Он проверяет семь профилей,
целостность тела/свойств, release → повторную доставку → accept. Во всех итоговых
конфигурациях Д13 этот флаг включён. Обычный автономный прогон без четырёх брокеров
может пропустить этот отдельный PHPT с явной причиной. CI имеет обязательную
семиверсионную задачу brokers, в которой такой пропуск недопустим.
Windows workflow также требует четыре брокера: runner variables
ARTEMIS_BROKER_HOST, ARTEMIS_BROKER_PORTS и ARTEMIS_BROKER_FIXTURES задают общий host,
список `broker.port=port` через запятую и путь к тестовым сертификатам. Локальный
wrapper test-acceptance-windows.ps1 задаёт эти параметры для compose.acceptance.yaml.

Общий каталог `broker.lock` сериализует доступ к фиксированным тестовым очередям
между Windows и Linux. Закрытие процесса в середине проверки требует вручную
проверить отсутствие работающего теста перед удалением оставшегося lock-каталога.
В штатном завершении блокировка снимается в finally/trap.

В `.codex/results/d13` сохраняются build/phpt/api, версии PHP/Proton, хеш
бинарного расширения, общий C-хеш, хеш набора тестов и stub. Неожиданные SKIP,
FAIL/WARN/LEAK и несовпадение API останавливают запуск. Исторические результаты
Д9–Д12 не переписываются.

Эмулятор запускается отдельной фазой с официальными Microsoft-образами и
ACCEPT_EULA=Y (см. условия использования образов). На машине с ограниченной
памятью запускайте его после основной матрицы:

```powershell
docker compose -p artemis-d13-sb -f docker/compose.servicebus.yaml up -d sql servicebus
./scripts/test-emulator-matrix.ps1
docker compose -p artemis-d13-sb -f docker/compose.servicebus.yaml down -v
```

Очередь и топик с подпиской проверяются на каждой release-ветке PHP отдельно.
Эмулятор не подтверждает облачные TLS/WSS, Entra ID, ARM/RBAC или lock metadata.
Настоящие TLS/mTLS/WSS, отказы сертификатов и таймауты проверяет
`scripts/test-tls-broker.ps1 -WebSocket`; `scripts/run-fuzz-workspace.sh` запускает
100000 мутаций под ASan/UBSan. Независимый сетевой Proton C-клиент и все секции:
`scripts/run-sections.sh`. Чтение каталогов и права management:
`scripts/management-evidence.sh` с фазами management/https/disabled.
После полной матрицы `scripts/test-acceptance-integrations.ps1` выполняет эти
проверки последовательно, пересоздаёт Artemis перед чтением каталогов и запускает
эмулятор после остановки остальных брокеров. Параметр Phase позволяет отдельно
выполнить primary, disabled или emulator. Перед заменой стенда скрипт требует
успешной проверки всех 28 конфигураций через collect-d13.py --matrix-only.

После сверки артефактов и сбора сводки стенд удаляется только своим project name:

```powershell
docker compose -p artemis-d13 -f docker/compose.brokers.yaml -f docker/compose.management.yaml -f docker/compose.acceptance.yaml down -v --remove-orphans
```
