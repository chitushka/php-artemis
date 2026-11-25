<?php

namespace Artemis;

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
    /** @param array $values TLS, политика SASL, routingType и лимиты; см. README. */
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
    /** @return void Закрывает соединение; повторный вызов безопасен. */
    public function close(): void {}
    /** @return bool Локальное состояние, без проверки доступности сервера по сети. */
    public function isOpen(): bool {}
    /** @return Session Новая нативная сессия AMQP. */
    public function createSession(): Session {}
    /** @param int $timeoutMs Ожидание событий; ноль означает неблокирующий проход. @return bool Были сетевые события. */
    public function poll(int $timeoutMs = 0): bool {}
}

/** Сессия удерживает соединение до уничтожения всех своих каналов. */
final class Session
{
    /** Создаётся исключительно фабрикой Connection::createSession(). */
    private function __construct() {}
    /** @param string $address Адрес AMQP. @return Sender Новый канал отправки. */
    public function createSender(string $address): Sender {}
    /** @param string $address Адрес AMQP. @return Receiver Новый канал приёма. */
    public function createReceiver(string $address): Receiver {}
    /** @return void Закрывает сессию и запрещает дальнейшую работу её каналов. */
    public function close(): void {}
}

/** Отправитель удерживает сессию и соединение. */
final class Sender
{
    /** Создаётся исключительно фабрикой Session::createSender(). */
    private function __construct() {}
    /** @param Message $message Сообщение до 16 МиБ в кодированном виде. @return void Ждёт ACCEPTED. */
    public function send(Message $message): void {}
    /**
     * @param Message[] $messages До 1024 сообщений; окно задаётся ConnectionOptions.
     * @return array Список outcome/conditionName в порядке входа; при исключении см. results.
     */
    public function sendBatch(array $messages): array {}
    /** @return void Закрывает канал отправки. */
    public function close(): void {}
}

/** Получатель удерживает сессию и соединение. */
final class Receiver
{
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
    /** @return void Закрывает канал приёма. */
    public function close(): void {}
}

/** Неподтверждённая доставка удерживает получателя, соединение и сообщение. */
final class Delivery
{
    /** Создаётся исключительно методом Receiver::receiveDelivery(). */
    private function __construct() {}
    /** @return Message Сообщение доступно и после закрытия соединения. */
    public function getMessage(): Message {}
    /** @return void Подтверждает обработку; повторный accept идемпотентен. */
    public function accept(): void {}
    /** @return void Отклоняет сообщение согласно политике брокера. */
    public function reject(): void {}
    /** @return void Освобождает доставку для повторной обработки. */
    public function release(): void {}
}

/** Сообщение со строковым/бинарным телом AMQP и скалярными application-properties. */
final class Message
{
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
