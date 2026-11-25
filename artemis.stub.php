<?php

namespace Artemis;

/** Ошибка настройки, транспорта, протокола или состояния ресурса. */
class Exception extends \Exception {}
/** Истёк таймаут подключения, открытия endpoint или отправки. */
class TimeoutException extends Exception {}

/** Одноразовое соединение AMQP 1.0; нативные ресурсы освобождаются автоматически. */
final class Connection
{
    /** @param int $timeoutMs Предел сетевого ожидания в миллисекундах, 1–2147483647. */
    public function __construct(int $timeoutMs = 5000) {}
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
    /** @return void Закрывает канал приёма. */
    public function close(): void {}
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
}
