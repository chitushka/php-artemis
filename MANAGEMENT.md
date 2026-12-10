# Чтение управления брокером — Д11

`Artemis\Management` — отдельный клиент, который не открывает AMQP-соединение.
Его отказ не закрывает Connection и не меняет подтверждения доставки. Клиент
выполняет только GET и Jolokia `list`/`search`/`read`; методов записи и `exec` нет.
Предоставляйте отдельные credentials с правами чтения. AMQP SAS/CBS-токены
и management credentials не смешиваются.

## Провайдеры и ресурсы

| provider | endpoint | Идентификаторы |
| --- | --- | --- |
| artemis | https://host:8161/console/jolokia | Точное имя MBean; шаблон для перечисления |
| activemq-classic | https://host:8161/api/jolokia | Точное имя MBean; шаблон для перечисления |
| jolokia | Явный URL агента | Имена и типы исходного JMX-провайдера |
| qpid | https://host:port | `broker`, `port`, `queue/<node>/<vhost>/<queue>` и остальные категории модели |
| azure | https://management.azure.com | Полный ARM resource ID внутри настроенного scope |

JMX-каталог содержит все опубликованные domains/MBeans, атрибуты, Java-типы,
описания и остальные поля провайдера. Доступны брокер, адреса, очереди, топики,
подписки, соединения, политики и счётчики в той мере, в которой они опубликованы
как читаемые атрибуты. Описания операций в каталоге сохраняются; клиент их не вызывает.
Qpid использует `/service/metadata` и `/api/<apiVersion>/<resource>`; категория
для getAttributes выбирается без учёта регистра из первого компонента resource.
Сохраняются подтипы, defaultValue, derived, validValues и прочие поля схемы.
Родительские ресурсы и их context можно читать отдельно. Возвращаются значения,
которые публикует GET интерфейс данной версии; скрытые пароли не восстанавливаются.

Azure использует ARM API `2024-01-01` для namespaces, queues, topics,
subscriptions и rules. `scope` — `/subscriptions/<id>` либо
`/subscriptions/<id>/resourceGroups/<group>`. getCatalog читает ресурс провайдера
Microsoft.ServiceBus на уровне подписки. Для чтения коллекций передайте ID
коллекции в listResources; пустой resource перечисляет namespaces в scope.
getAttributes строит каталог JSON pointers из фактически полученных полей:
`jsonType` — наблюдаемый тип, `declaredType=null` — отсутствие runtime-схемы,
`origin=response`. Это не утверждение, что отсутствующее поле не поддерживается
другим тарифом. Каталог ограничен 4096 полями с явным limit_exceeded при усечении.

getMetricDefinitions читает Azure Monitor API `2018-01-01`; readMetrics —
`2023-10-01`. Для выбора опубликованных метрик доступны настройки metricNames
(имена через запятую), metricTimespan, metricInterval, metricAggregation,
metricFilter. Без них действует выбор Azure Monitor по умолчанию. Сохраняются
unit, dimensions, timeseries, countDetails и специфичные поля, включая
lockDuration, maxDeliveryCount и настройки dead-letter. Приложение получает Entra ID
access token для ARM; права Monitor могут отличаться от прав Service Bus.
SAS для AMQP не является management-токеном ARM.

**Облачная совместимость Azure не подтверждена.** REST-контракт проверен
изолированным сервером, включая пагинацию, отсутствующие поля разных моделей и
401/403. Проверка реальных ARM/RBAC, Monitor и тарифов исключена из этого выпуска
по явному решению пользователя от 10 декабря 2026 года. Финальный пункт PLAN.md
закрыт отказом от проверки; облачная совместимость не заявляется.
Решение: [ACCEPTANCE.md](ACCEPTANCE.md). Эмулятор Service Bus ARM и Azure Monitor
не реализует.

## Пример

```php
$management = new Artemis\Management('artemis',
    'https://broker.example.org:8161/console/jolokia', [
        'username' => 'reader', 'password' => $managementPassword,
        'caFile' => '/certs/ca.crt',
        'origin' => 'https://broker.example.org:8161',
    ]);
$page = $management->listResources('org.apache.activemq.artemis:*', '', 50);
foreach ($page['data']['value'] ?? [] as $resource) {
    $result = $management->read($resource['value']);
    // Проверяйте общий статус и отдельные статусы result.attributes.
}
```

Все семь методов описаны в [artemis.stub.php](artemis.stub.php): getCatalog,
listResources, getAttributes, read, getMetricDefinitions, readMetrics и конструктор.
В read можно выбрать до 1024 имён JMX-атрибутов либо полей/JSON pointers REST
(`name`, `/properties/lockDuration`, `/statistics/queueDepthMessages`).
JSON pointer поддерживает массивы и escape `~0`/`~1`. Пустой список читает всё:
JMX — каждый атрибут каталога отдельно; REST — полный опубликованный ресурс.

## Значения и статусы

Общий ответ: `status`, `provider`, `source` (настроенный endpoint), `resource`,
`httpStatus`, `partial`, `nextCursor`, `data`. Для выбранных атрибутов read
возвращает `attributes[name]` со status/value, у JMX также metadata.
Успешные REST-ответы сохраняются целиком. JMX и страницы дополнительно сохраняют
исходный типизированный документ в `response`, а data содержит значение/страницу.
HTTP-код в Jolokia-ошибке может быть кодом вложенного ответа агента.

| status | Значение |
| --- | --- |
| ok | Значение получено; null и пустое значение также успешны |
| partial | Часть выбранных атрибутов недоступна; смотрите каждый status |
| unsupported | Нет адаптера/операции; HTTP 405/501 |
| missing | HTTP 404, отсутствующий атрибут/ресурс |
| forbidden | HTTP 401/403 либо отказ авторизации JMX |
| transport_error | Нет соединения/HTTPS, отключённый endpoint или сетевой сбой |
| timeout | Исчерпан временной бюджет |
| limit_exceeded | Превышены байты, число узлов или размер каталога |
| invalid_response | Некорректный JSON/формат, редирект или неожиданный HTTP-код |
| unavailable | HTTP 429/5xx или недоступный поставщик токена |

Без запроса к сети невозможно отличить отключённое управление от недоступного
порта: это transport_error с httpStatus=0. Ошибочные URL/параметры вызывают
Artemis\Exception; исключения пользовательских callbacks передаются приложению.
Тела ошибок, stack trace агента и HTTP-диагностика в результат не включаются.

Каждый JSON-узел — `['type'=>..., 'value'=>...]`. Типы: object, array, string,
integer, number, bool, null. Числа представлены точным исходным текстом:
`18446744073709551615`, `-0`, `1.2300e+1000` не проходят через PHP int/float.
Объект — список пар `[stringKey, typedNode]`, массив — список узлов. Это сохраняет
порядок, числовые имена ключей, null, пустые object/array/string и неизвестные поля.
Дублирующиеся JSON-ключи, неверный UTF-8/Unicode и глубина больше 32 отклоняются.
JSON-типы не подменяют нативные типы JMX/Qpid: последние сохраняются в каталоге.

## Пределы и защита транспорта

| Настройка | По умолчанию | Предел/назначение |
| --- | --- | --- |
| timeoutMs | 5000 | 1–60000 мс на операцию, включая последовательные JMX-чтения |
| maxResponseBytes | 8388608 | 1–67108864 суммарных байт тела за операцию |
| maxResponseNodes | 65536 | 1–1048576 суммарных JSON-узлов за операцию |
| username/password | пусто | Basic; передаются только настроенному endpoint |
| token | отсутствует | Bearer token |
| tokenProvider | отсутствует | callback без аргументов, возвращающий токен перед каждым HTTP-запросом |
| caFile/peerName | системный CA / host | Доверие и проверяемое TLS-имя |
| origin | отсутствует | Явный Origin, разрешённый политикой Jolokia |
| scope/apiVersion | см. выше | ARM scope; версия REST API Qpid/Azure |
| allowInsecureHttp | false | Явное разрешение HTTP для изолированного стенда |
| adapter | отсутствует | Собственный адаптер, описанный ниже |

TLS всегда проверяет сертификат, имя и срок действия. Нужна PHP stream-обёртка
HTTPS (обычно ext/openssl); ext/json и libcurl не требуются. Redirect не выполняется.
URL credentials, query и fragment в endpoint запрещены. Идентификаторы REST не
могут выходить через dot segments или вложенное percent encoding. Временной
бюджет применяется между запросами/чтениями; системный DNS и пользовательские
callbacks могут блокировать дольше него. Проверка бюджета после callback не
запускает новый HTTP-запрос при его исчерпании.

Увеличение лимитов требует соответствующего PHP memory_limit: типизированное
дерево занимает больше памяти исходного JSON. Крупный JMX-каталог можно обходить
через listResources + getAttributes, не запрашивая сразу всю модель.
Снимки и их массивы не содержат нативных сетевых ресурсов. GC видит callbacks,
включая циклические ссылки. Для PHP до 8.2 задавайте zend.exception_ignore_args=1,
если приложение записывает аргументы исключений в журнал; в 8.2+ options конструктора
помечены SensitiveParameter.

listResources возвращает 1–1000 элементов. JMX/Qpid используют локальное смещение
в ограниченном ответе провайдера, Azure сохраняет server nextLink и смещение
внутри страницы. Передавайте nextCursor без изменений и с тем же resource.
Azure cursor проверяется на тот же endpoint и scope перед отправкой credentials.
Коллекции живые: изменение порядка/состава между страницами не является snapshot
транзакцией. nextLink сохраняется в исходном response для проверки; посторонний URL
никогда не запрашивается.

## Собственный адаптер

```php
$m = new Artemis\Management('other', 'https://management.example.org', [
    'adapter' => function (string $operation, array $arguments): array {
        // Реализуйте только чтение документированного API другого брокера.
        return ['status' => 'unsupported', 'data' => null];
    },
]);
```

Операции callback: catalog, resources, attributes, read, metricDefinitions,
metrics. arguments содержит resource, для resources также cursor/limit, для
выборочного read — attributes. Callback возвращает общий envelope со status;
он отвечает за типы, свои непрозрачные cursors, права, ограничения и transport.
Нативные HTTP-лимиты к чужому callback не применяются. Неизвестный provider без
адаптера возвращает unsupported.

## Воспроизведение

Дополнительный профиль `docker/compose.management.yaml` включает роли reader/denied
и публикует AMQP/WS только на loopback для Windows PHPT. Пароли публичные тестовые.
Не используйте профиль для production. Конфигурации брокеров закреплены digest
в compose.brokers.yaml.

```sh
docker compose -p artemis-d11 -f docker/compose.brokers.yaml -f docker/compose.management.yaml up -d --wait artemis classic qpid
docker compose -p artemis-d11 -f docker/compose.brokers.yaml -f docker/compose.management.yaml run --rm test sh /project/scripts/run-management.sh
docker compose -p artemis-d11 -f docker/compose.brokers.yaml -f docker/compose.management.yaml down -v
```

Для отдельной проверки действительно отключённого управления используйте другой
проект и `docker/compose.management-disabled.yaml` вместо management.yaml,
запуская тот же run-management.sh. Профиль исключает web listener/приложение,
сохраняя AMQP listeners и отдельный round-trip с ручным подтверждением.

PHPT 010/219/220 запускаются на каждой ветке PHP без cloud credentials.
Отдельный прогон сравнивает прямые JSON API с Management, счётчики во время
AMQP-обмена, роли и недоступный management endpoint. HTTPS проверяется с доверенным,
неизвестным CA, неправильным именем и истёкшим сертификатом. Фактическая сводка:
[TESTING.md](TESTING.md), [tests/results/d11.json](tests/results/d11.json).
