<?php

namespace Artemis;

/** Независимый клиент документированного интерфейса управления брокером. */
final class Management
{
    /** @param string $provider artemis, activemq-classic, jolokia, qpid, azure либо имя собственного адаптера. @param string $endpoint Базовый HTTPS URL без credentials и query. @param array $options Права чтения, TLS, лимиты и необязательные callbacks. */
    public function __construct(string $provider, string $endpoint, array $options = []) {}
    /** @return array Каталог ресурсов и опубликованная модель провайдера. */
    public function getCatalog(): array {}
    /** @param string $resource Коллекция или шаблон MBean. @param string $cursor Продолжение предыдущего ответа. @param int $limit Число элементов 1–1000. @return array Типизированная страница и nextCursor. */
    public function listResources(string $resource = '', string $cursor = '', int $limit = 100): array {}
    /** @param string $resource Идентификатор ресурса. @return array Опубликованный каталог атрибутов и их типов. */
    public function getAttributes(string $resource): array {}
    /** @param string $resource Идентификатор ресурса. @param array $attributes Имена атрибутов либо JSON pointers; пустой список читает всё. @return array Значения и статусы доступности. */
    public function read(string $resource, array $attributes = []): array {}
    /** @param string $resource ARM resource ID. @return array Определения метрик Azure Monitor. */
    public function getMetricDefinitions(string $resource): array {}
    /** @param string $resource ARM resource ID. @return array Метрики Azure Monitor с типами и единицами. */
    public function readMetrics(string $resource): array {}
}

/** Ошибка настройки, транспорта, протокола или состояния ресурса. */
class Exception extends \Exception
{
    /** @var string|null Фаза операции. */
    public $phase;
    /** @var string|null Символ AMQP condition. */
    public $conditionName;
    /** @var string|null Описание ошибки. */
    public $remoteDescription;
    /** @var int Числовой AMQP outcome, ноль при отсутствии. */
    public $outcome = 0;
    /** @var bool Результат передачи неизвестен; слепой повтор недопустим. */
    public $outcomeUnknown = false;
    /** @var array|null Частичные результаты sendBatch. */
    public $results;
    /** @var int Число сетевых попыток Connection::connect(). */
    public $attempts = 0;
    /** @var int Индекс последнего сервера в endpoints; -1 до выбора. */
    public $endpointIndex = -1;
}
/** Ошибка транспорта, подключения или состояния соединения. */
class ConnectionException extends Exception {}
/** Ошибка сессии или канала. */
class LinkException extends Exception {}
/** Отрицательный либо неизвестный результат доставки. */
class DeliveryException extends Exception {}
/** Истёк таймаут подключения, открытия endpoint или отправки. */
class TimeoutException extends Exception {}

/** Проверенные параметры подключения; соединение копирует их при создании. */
final class ConnectionOptions
{
    /** @param array $values TLS, amqpHostname, saslMechanism, routingType, capturePeer и лимиты; см. README и REMOTE. */
    public function __construct(array $values = []) {}
}

/** Представление AMQP-типа, который нельзя передать обычным PHP-скаляром без потерь. */
final class AmqpValue
{
    /** @param string $type ulong, uuid, binary или string. @param string $value Точное значение. */
    public function __construct(string $type, string $value) {}
    /** @return string Название типа AMQP. */
    public function getType(): string {}
    /** @return string Десятичный ulong, канонический UUID либо точные байты. */
    public function getValue(): string {}
}

/** Одноразовое соединение AMQP 1.0; нативные ресурсы освобождаются автоматически. */
final class Connection
{
    /** @return array Независимый снимок AMQP и транспорта; capturePeer включает точные поля wire. */
    public function getRemoteInfo(): array {}
    /** @param int $timeoutMs Предел сетевого ожидания в миллисекундах, 1–2147483647. */
    public function __construct(int $timeoutMs = 5000, ?ConnectionOptions $options = null) {}
    /**
     * Подключается к серверу; непустой username выбирает SASL PLAIN, иначе ANONYMOUS.
     * @param string $host Имя DNS либо IP без схемы и порта.
     * @param int $port Порт TCP, 1–65535.
     * @param string $username Имя пользователя.
     * @param string $password Пароль пользователя.
     * @return void
     */
    public function open(string $host, int $port = 5672, string $username = '', string $password = ''): void {}
    /**
     * @param array $endpoints Список 1–32 серверов: host, port, username, password.
     * @param int $timeoutMs Таймаут каждой попытки и операций возвращённого соединения.
     * @param ConnectionOptions|null $options Общая политика TLS/SASL и лимиты.
     * @param array $retry maxAttempts (по умолчанию число серверов), initialBackoffMs=100,
     * maxBackoffMs=1000, totalTimeoutMs=30000. См. README о допустимых повторах.
     * @return Connection Новый объект; повторяются только сетевые подключения, никогда сообщения.
     */
    public static function connect(array $endpoints, int $timeoutMs = 5000, ?ConnectionOptions $options = null, array $retry = []): Connection {}
    /**
     * @param string $poolName Имя пула, 1–128 байтов.
     * @param string $host Имя сервера. @param int $port Порт TCP/TLS.
     * @param string $username Имя SASL. @param string $password Пароль SASL.
     * @param int $timeoutMs Таймаут проверки аренды и последующих операций.
     * @param ConnectionOptions|null $options Настройки; WebSocket в пул не принимается.
     * @return Connection Аренда в текущем потоке; возврат только явным release после уничтожения потомков.
     */
    public static function persistent(string $poolName, string $host, int $port = 5672, string $username = '', string $password = '', int $timeoutMs = 5000, ?ConnectionOptions $options = null): Connection {}
    /** @return void Возвращает очищенную persistent-аренду в пул; текущий объект закрывается. */
    public function release(): void {}
    /** @return void Закрывает свободные соединения пула текущего потока. */
    public static function clearPersistentPool(): void {}
    /** @return array Счётчики idle, limit, hits, misses без адресов и секретов. */
    public static function persistentPoolStats(): array {}
    /** @return void Закрывает соединение; повторный вызов безопасен. */
    public function close(): void {}
    /** @return bool Локальное состояние, без проверки доступности сервера по сети. */
    public function isOpen(): bool {}
    /** @return Session Новая нативная сессия AMQP. */
    public function createSession(): Session {}
    /** @param int $timeoutMs Ожидание событий; ноль означает неблокирующий проход. @return bool Были сетевые события. */
    public function poll(int $timeoutMs = 0): bool {}
    /**
     * Передаёт или обновляет SAS/JWT через $cbs до открытия канала ресурса.
     * @param string $audience URI ресурса, которому выдаются права.
     * @param string $token Токен; в диагностику не включается.
     * @param string $type jwt или servicebus.windows.net:sastoken.
     * @param int $expiresAt Срок действия в секундах Unix; обновить повторным вызовом до истечения.
     * @return void Успех требует коррелированного ответа CBS с кодом 2xx.
     */
    public function putToken(string $audience, string $token, string $type, int $expiresAt): void {}
}

/** Сессия удерживает соединение до уничтожения всех своих каналов. */
final class Session
{
    /** @return array Последние входящие Begin/Flow/End, источник и доступность каждого поля. */
    public function getRemoteInfo(): array {}
    /** Создаётся исключительно фабрикой Connection::createSession(). */
    private function __construct() {}
    /** @param string $address Адрес AMQP. @param array $options Параметры source/target из README. @return Sender Новый канал отправки. */
    public function createSender(string $address, array $options = []): Sender {}
    /** @param string $address Адрес AMQP. @param array $options Параметры source/target из README. @return Receiver Новый канал приёма. */
    public function createReceiver(string $address, array $options = []): Receiver {}
    /** @param Connection $connection Новое открытое соединение. @return Session Независимая сессия без прежних доставок. */
    public function recreate(Connection $connection): Session {}
    /** @return Transaction Объявляет локальную транзакцию AMQP в этой сессии. */
    public function beginTransaction(): Transaction {}
    /** @return void Закрывает сессию и запрещает дальнейшую работу её каналов. */
    public function close(): void {}
}

/** Локальная транзакция AMQP; уничтожение незавершённого объекта закрывает соединение для отката. */
final class Transaction
{
    /** Создаётся исключительно методом Session::beginTransaction(). */
    private function __construct() {}
    /** @param Sender $sender Отправитель той же Session. @param Message $message Сообщение. @return void Ждёт предварительного outcome до commit. */
    public function send(Sender $sender, Message $message): void {}
    /** @param Delivery $delivery Доставка той же Session. @return void Подтверждение вступает в силу при commit. */
    public function accept(Delivery $delivery): void {}
    /** @return void Подтверждает отправки и доставки одной локальной транзакции. */
    public function commit(): void {}
    /** @return void Отменяет отправки и освобождает доставки для повторного приёма. */
    public function rollback(): void {}
    /** @return bool Локальное состояние транзакции. */
    public function isActive(): bool {}
}

/** Отправитель удерживает сессию и соединение. */
final class Sender
{
    /** @return Delivery|null Снимок и метаданные последней подготовленной отправки. */
    public function getLastDelivery(): ?Delivery {}
    /** @return array Последние входящие Attach/Flow/Detach с точными типами и признаками присутствия. */
    public function getRemoteInfo(): array {}
    /** Создаётся исключительно фабрикой Session::createSender(). */
    private function __construct() {}
    /** @param Message $message Сообщение до 16 МиБ в кодированном виде. @return void Ждёт ACCEPTED. */
    public function send(Message $message): void {}
    /** @param Message $message Сообщение копируется в буфер операции. @return Operation Отправка без сетевого ожидания; продвигается poll. */
    public function sendAsync(Message $message): Operation {}
    /**
     * @param Message[] $messages До 1024 сообщений; окно задаётся ConnectionOptions.
     * @return array Список outcome/conditionName в порядке входа; при исключении см. results.
     */
    public function sendBatch(array $messages): array {}
    /** @param Session $session Сессия другого Connection. @return Sender Новый канал с прежним адресом и настройками нового Connection. */
    public function recreate(Session $session): Sender {}
    /** @return void Закрывает канал отправки. */
    public function close(): void {}
}

/** Получатель удерживает сессию и соединение. */
final class Receiver
{
    /** @return array Последние входящие Attach/Flow/Detach с точными типами и признаками присутствия. */
    public function getRemoteInfo(): array {}
    /** Создаётся исключительно фабрикой Session::createReceiver(). */
    private function __construct() {}
    /**
     * Выдаёт кредит на одно сообщение; подтверждает получение после декодирования.
     * @param int|null $timeoutMs Предел ожидания; null берёт значение из Connection.
     * @return Message|null Сообщение либо null при таймауте.
     */
    public function receive(?int $timeoutMs = null): ?Message {}
    /** @param int|null $timeoutMs Предел ожидания. @return Delivery|null Доставка без автоматического подтверждения. */
    public function receiveDelivery(?int $timeoutMs = null): ?Delivery {}
    /** @param int|null $timeoutMs Предел ожидания. @return Operation Ручной приём: результат Delivery либо null при таймауте. */
    public function receiveAsync(?int $timeoutMs = null): Operation {}
    /** @param Session $session Сессия другого Connection. @return Receiver Новый канал с прежним адресом; старые Delivery не переносятся. */
    public function recreate(Session $session): Receiver {}
    /** @return void Закрывает канал приёма. */
    public function close(): void {}
}

/** Неблокирующая операция; обслуживается poll и не вызывает пользовательские callbacks. */
final class Operation
{
    /** @return Delivery|null Доставка конкретной sendAsync либо null для приёма. */
    public function getDelivery(): ?Delivery {}
    /** Создаётся методами sendAsync/receiveAsync. */
    private function __construct() {}
    /** @return bool Готовность без сетевого ожидания. */
    public function isComplete(): bool {}
    /** @return Delivery|null Для приёма Delivery/null, для отправки null; сохранённая ошибка выбрасывается повторно. */
    public function getResult() {}
    /** @return void Отменяет ожидание; начатая отправка закрывает Connection с неизвестным исходом. */
    public function cancel(): void {}
}

/** Входящая доставка для подтверждения либо независимый снимок исходящей отправки. */
final class Delivery
{
    /** @return array Доступные tag, message-format, disposition и settlement с указанием источника. */
    public function getInfo(): array {}
    /** Создаётся методами приёма или отправки. */
    private function __construct() {}
    /** @return Message Входящее сообщение либо рабочая копия исходящего снимка; доступно после закрытия. */
    public function getMessage(): Message {}
    /** @return void Подтверждает обработку; повторный accept идемпотентен. */
    public function accept(): void {}
    /** @return void Отклоняет сообщение согласно политике брокера. */
    public function reject(): void {}
    /** @return void Освобождает доставку для повторной обработки. */
    public function release(): void {}
}

/** Все секции и типы AMQP 1.0; совместимые методы простых сообщений сохранены. */
final class Message
{
    /** @return array Сохранённые метаданные доставки либо пустой массив для локального сообщения. */
    public function getDeliveryInfo(): array {}
    /** @return array Упорядоченные секции name/value/encoded с точными AMQP-типами. */
    public function getSections(): array {}
    /** @param array $values Список секций name/value. @return Message Текущий объект. */
    public function setSections(array $values): Message {}
    /** @param string $name Имя секции. @return array Присутствие и все вхождения секции. */
    public function getSection(string $name): array {}
    /** @param string $name Имя секции. @param array|null $value Типизированный узел либо удаление секции. @return Message Текущий объект. */
    public function setSection(string $name, ?array $value): Message {}
    /** @return array Пять полей header: присутствие, точный тип и default. */
    public function getHeaderFields(): array {}
    /** @param array $values Типизированные поля header. @return Message Текущий объект. */
    public function setHeaderFields(array $values): Message {}
    /** @return array Тринадцать полей properties с точными типами и присутствием. */
    public function getPropertyFields(): array {}
    /** @param array $values Типизированные поля properties. @return Message Текущий объект. */
    public function setPropertyFields(array $values): Message {}
    /** @return string|null Неизменные исходные байты, фактически полученные по сети. */
    public function getReceivedEncoded(): ?string {}
    /** @return string|null Байты последней подготовки этого объекта к отправке. */
    public function getPreparedEncoded(): ?string {}
    /** @param string $body Бинарное тело; нулевые байты допустимы. */
    public function __construct(string $body = '') {}
    /** @param string $body Новое бинарное тело. @return Message Текущий объект. */
    public function setBody(string $body): Message {}
    /** @return string Бинарное либо строковое тело AMQP, пустая строка при отсутствии. */
    public function getBody(): string {}
    /** @param array<string, string|int|float|bool|null> $values Новые свойства. @return Message Текущий объект. */
    public function setProperties(array $values): Message {}
    /** @return array<string, string|int|float|bool|null> Карта application-properties. */
    public function getProperties(): array {}
    /** @param array $values Частичное изменение durable (bool), priority (0–255), ttl (мс). @return Message Текущий объект. */
    public function setHeaders(array $values): Message {}
    /** @return array{durable: bool, priority: int, ttl: int} Заголовки сообщения. */
    public function getHeaders(): array {}
    /** @param string $value Тема. @return Message Текущий объект. */
    public function setSubject(string $value): Message {}
    /** @return string|null Тема сообщения. */
    public function getSubject(): ?string {}
    /** @param string $value Тип содержимого. @return Message Текущий объект. */
    public function setContentType(string $value): Message {}
    /** @return string|null Тип содержимого. */
    public function getContentType(): ?string {}
    /** @param string $value Строковый идентификатор. @return Message Текущий объект. */
    public function setMessageId(string $value): Message {}
    /** @return string|null Строковый идентификатор сообщения. */
    public function getMessageId(): ?string {}
    /** @param string $value Строковый идентификатор корреляции. @return Message Текущий объект. */
    public function setCorrelationId(string $value): Message {}
    /** @return string|null Строковый идентификатор корреляции. */
    public function getCorrelationId(): ?string {}
    /** @param AmqpValue $value Типизированный message-id. @return Message Текущий объект. */
    public function setMessageIdValue(AmqpValue $value): Message {}
    /** @return AmqpValue|null Типизированный message-id. */
    public function getMessageIdValue(): ?AmqpValue {}
    /** @param AmqpValue $value Типизированный correlation-id. @return Message Текущий объект. */
    public function setCorrelationIdValue(AmqpValue $value): Message {}
    /** @return AmqpValue|null Типизированный correlation-id. */
    public function getCorrelationIdValue(): ?AmqpValue {}
    /** @param string $value Свойство address. @return Message Текущий объект. */
    public function setAddress(string $value): Message {}
    /** @return string|null Свойство address. */
    public function getAddress(): ?string {}
    /** @param string $value Свойство reply-to. @return Message Текущий объект. */
    public function setReplyTo(string $value): Message {}
    /** @return string|null Свойство reply-to. */
    public function getReplyTo(): ?string {}
    /** @param mixed $value Скаляр, AmqpValue, список или карта со строковыми ключами. @return Message Текущий объект. */
    public function setBodyValue($value): Message {}
    /** @return mixed Структурированное тело с сохранением больших чисел и binary. */
    public function getBodyValue() {}
    /** @return string Полное кодированное AMQP-сообщение. */
    public function toEncoded(): string {}
    /** @param string $encoded Ограниченное по размеру/сложности сообщение. @return Message Декодированное сообщение. */
    public static function fromEncoded(string $encoded): Message {}
    /** @return int Заголовок delivery-count. */
    public function getDeliveryCount(): int {}
    /** @return bool delivery-count больше нуля. */
    public function isRedelivered(): bool {}
    /** @param array $values Annotations с ASCII-именами. @return Message Текущий объект. */
    public function setAnnotations(array $values): Message {}
    /** @return array Message-annotations. */
    public function getAnnotations(): array {}
}
