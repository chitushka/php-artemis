#include "artemis_core.h"

bool art_tls(art_object *c, pn_transport_t *transport, const char *host)
{
    const char *ca = art_option_string(c, "caFile");
    const char *cert = art_option_string(c, "certFile");
    const char *key = art_option_string(c, "keyFile");
    const char *peer = art_option_string(c, "peerName");
    if (!art_option_bool(c, "tls")) return true;
    c->as.connection->ssl_domain = pn_ssl_domain(PN_SSL_MODE_CLIENT);
    if (!c->as.connection->ssl_domain || (ca && pn_ssl_domain_set_trusted_ca_db(c->as.connection->ssl_domain, ca) != 0) ||
        ((cert || key) && (!cert || !key || pn_ssl_domain_set_credentials(c->as.connection->ssl_domain, cert, key, art_option_string(c, "keyPassword")) != 0)) ||
        pn_ssl_domain_set_peer_authentication(c->as.connection->ssl_domain, PN_SSL_VERIFY_PEER_NAME, NULL) != 0 ||
        pn_ssl_init(pn_ssl(transport), c->as.connection->ssl_domain, NULL) != 0 ||
        pn_ssl_set_peer_hostname(pn_ssl(transport), peer ? peer : host) != 0) {
        art_raise(art_connection_error_ce, "Не удалось настроить TLS с проверкой сервера", "tls", NULL, 0, false);
        return false;
    }
    return true;
}

art_object *art_connection_of(art_object *object)
{
    if (object->std.ce == art_connection_ce) {
        return object;
    }
    if (Z_ISUNDEF(object->refs[ART_REF_PARENT])) {
        art_throw("Объект не инициализирован фабричным методом");
        return NULL;
    }
    if (object->std.ce == art_session_ce) {
        return ART_OBJ(&object->refs[ART_REF_PARENT]);
    }
    return art_connection_of(ART_OBJ(&object->refs[ART_REF_PARENT]));
}

bool art_require(art_object *object, art_object **connection)
{
    art_object *c = art_connection_of(object);
    if (c == NULL) {
        return false;
    }
    if (!c->active || c->as.connection->connection == NULL || c->failed || !object->active) {
        art_raise(art_connection_error_ce, art_error_text(c), "state", c->condition ? ZSTR_VAL(c->condition) : NULL, 0, false);
        return false;
    }
    if (object->failed) {
        art_raise(art_link_error_ce, art_error_text(object), "state", object->condition ? ZSTR_VAL(object->condition) : NULL, 0, false);
        return false;
    }
    if ((object->std.ce == art_sender_ce || object->std.ce == art_receiver_ce) && object->as.endpoint->operation) {
        art_raise(art_link_error_ce, "Канал занят незавершённой Operation", "busy", NULL, 0, false);
        return false;
    }
    if ((object->std.ce == art_sender_ce || object->std.ce == art_receiver_ce || object->std.ce == art_transaction_ce) &&
        (!ART_OBJ(&object->refs[ART_REF_PARENT])->active || ART_OBJ(&object->refs[ART_REF_PARENT])->failed)) {
        art_throw("Сессия закрыта");
        return false;
    }
    *connection = c;
    return true;
}

/* Ошибка сохраняется до освобождения события, содержащего текст Proton. */
void art_condition(art_object *c, pn_condition_t *condition, const char *fallback)
{
    const char *name = pn_condition_get_name(condition);
    const char *description = pn_condition_get_description(condition);
    if (c->error) zend_string_release(c->error);
    if (c->condition) zend_string_release(c->condition);
    c->condition = name ? zend_string_init(name, strlen(name), 0) : NULL;
    c->error = zend_strpprintf(0, "%s: %s", name ? name : fallback,
        description ? description : "Удалённый узел закрыл AMQP endpoint");
    c->failed = true;
}



bool art_encode(pn_message_t *message, size_t limit, char **buffer, size_t *capacity, size_t *length);

/* Окно ограничено одновременно числом доставок и суммой байтов до подтверждения. */
int art_batch_progress(art_object *c, art_wait *w)
{
    size_t i;
    for (i = 0; i < w->next; i++) {
        art_batch_item *item = &w->items[i];
        uint64_t outcome;
        pn_condition_t *condition;
        const char *name;
        if (!item->delivery || item->done || !item->advanced) continue;
        outcome = pn_delivery_remote_state(item->delivery);
        if ((outcome == 0 || outcome == PN_RECEIVED) && !pn_delivery_settled(item->delivery)) continue;
        item->outcome = outcome;
        condition = pn_disposition_condition(pn_delivery_remote(item->delivery));
        name = pn_condition_get_name(condition);
        if (name) item->condition = zend_string_init(name, strlen(name), 0);
        if (!Z_ISUNDEF(item->capture)) art_delivery_record(ART_OBJ(&item->capture),item->delivery,"settled",true,outcome==0 || outcome==PN_RECEIVED,outcome);
        pn_delivery_settle(item->delivery);
        item->delivery = NULL; item->done = true;
        w->active--; w->completed++; w->inflight_bytes -= item->length;
        if (outcome == 0 || outcome == PN_RECEIVED) {
            w->unknown = true;
            art_raise(art_delivery_error_ce, "Брокер завершил доставку без окончательного исхода", "sendBatch", NULL, 0, true);
            return -1;
        }
    }
    while (w->next < w->count && (w->items[w->next].delivery || w->active < c->as.connection->max_unsettled)) {
        art_batch_item *item = &w->items[w->next];
        ssize_t sent;
        if (!item->delivery) {
            if (pn_link_credit(w->object->as.endpoint->link) <= 0) break;
            if (!item->buffer) {
                size_t limit = c->as.connection->max_message < c->as.connection->max_buffered ? c->as.connection->max_message : c->as.connection->max_buffered;
                uint64_t remote_limit = pn_link_remote_max_message_size(w->object->as.endpoint->link);
                if (remote_limit && remote_limit < limit) limit = (size_t) remote_limit;
                if (!art_message_encode(item->message, limit, &item->buffer, &item->capacity, &item->length)) {
                    if (EG(exception)) zend_clear_exception();
                    item->invalid = true; item->done = true;
                    if (item->buffer) { efree(item->buffer); item->buffer = NULL; }
                    w->next++; w->completed++; continue;
                }
                {zval sender;ZVAL_OBJ(&sender,&w->object->std);art_delivery_prepare(&sender,item->message,&item->capture);}
            }
            if (item->length > c->as.connection->max_buffered - w->inflight_bytes) break;
            (void) snprintf(item->tag, sizeof(item->tag), "%llu", (unsigned long long) ++c->as.connection->sequence);
            item->delivery = pn_delivery(w->object->as.endpoint->link, pn_dtag(item->tag, strlen(item->tag)));
            if (!item->delivery) { art_throw("Не удалось создать доставку пакета"); return -1; }
            item->started = true;
            art_delivery_record(ART_OBJ(&item->capture),item->delivery,"transferring",false,false,0);
            w->active++; w->inflight_bytes += item->length;
        }
        sent = pn_link_send(w->object->as.endpoint->link, item->buffer + item->offset, item->length - item->offset);
        if (sent < 0) { art_raise(art_delivery_error_ce, "Ошибка передачи пакета", "sendBatch", NULL, 0, true); return -1; }
        item->offset += (size_t) sent;
        if (item->offset != item->length) break;
        if (!pn_link_advance(w->object->as.endpoint->link)) { art_throw("Не удалось завершить доставку пакета"); return -1; }
        item->advanced = true;
        art_delivery_record(ART_OBJ(&item->capture),item->delivery,"sent",false,false,0);
        efree(item->buffer); item->buffer = NULL;
        w->next++;
    }
    return w->completed == w->count ? 1 : 0;
}

void art_settle_delivery(art_object *delivery, uint64_t outcome)
{
    art_object *receiver, *c, *session;
    if (!delivery->as.delivery) return;
    if (Z_ISUNDEF(delivery->refs[ART_REF_PARENT]) || Z_ISUNDEF(delivery->refs[ART_REF_ROOT])) {
        delivery->as.delivery->delivery = NULL; delivery->as.delivery->settled = true;
        delivery->as.delivery->settlement = outcome;
        return;
    }
    receiver = ART_OBJ(&delivery->refs[ART_REF_PARENT]);
    c = ART_OBJ(&delivery->refs[ART_REF_ROOT]);
    session = Z_ISUNDEF(receiver->refs[ART_REF_PARENT]) ? NULL : ART_OBJ(&receiver->refs[ART_REF_PARENT]);
    if (c->active && c->as.connection && c->as.connection->connection && receiver->as.endpoint && receiver->as.endpoint->link && session && session->as.endpoint && session->as.endpoint->session && delivery->as.delivery->delivery) {
        pn_delivery_update(delivery->as.delivery->delivery, outcome);
        art_delivery_record(delivery,delivery->as.delivery->delivery,"settled",true,false,outcome);
        pn_delivery_settle(delivery->as.delivery->delivery);
    }
    delivery->as.delivery->delivery = NULL;
    delivery->as.delivery->settled = true;
    delivery->as.delivery->settlement = outcome;
    if (receiver->as.endpoint && receiver->as.endpoint->unsettled > 0) receiver->as.endpoint->unsettled--;
}

/* Чтение фрагментов освобождает окно сессии даже для сообщений в несколько кадров. */
int art_progress(art_object *c, art_wait *w)
{
    art_object *o = w->object;
    if (w->kind == ART_CLOSE) {
        if (c->failed) return -1;
        return c->as.connection->remote_closed ? 1 : (c->as.connection->connection == NULL ? -1 : 0);
    }
    if (c->as.connection->connection == NULL || c->failed) {
        return -1;
    }
    if (o->failed || ((o->std.ce == art_sender_ce || o->std.ce == art_receiver_ce) && ART_OBJ(&o->refs[ART_REF_PARENT])->failed)) return -1;
    if (w->kind == ART_POLL) return w->activity ? 1 : 0;
    if (w->kind == ART_BATCH) return art_batch_progress(c, w);
    if (w->kind == ART_OPEN) {
        return (pn_connection_state(c->as.connection->connection) & PN_REMOTE_ACTIVE) != 0;
    }
    if (w->kind == ART_SESSION) {
        return (pn_session_state(o->as.endpoint->session) & PN_REMOTE_ACTIVE) != 0;
    }
    if (w->kind == ART_LINK) {
        if ((pn_link_state(o->as.endpoint->link) & PN_REMOTE_ACTIVE) == 0) return 0;
        if ((pn_link_is_receiver(o->as.endpoint->link) && pn_link_remote_snd_settle_mode(o->as.endpoint->link) == PN_SND_SETTLED) ||
            pn_link_remote_rcv_settle_mode(o->as.endpoint->link) != PN_RCV_FIRST) {
            pn_link_close(o->as.endpoint->link); o->active = false;
            art_raise(art_link_error_ce, "Брокер предложил несовместимый режим settlement", "open", NULL, 0, false); return -1;
        }
        return 1;
    }
    if (w->kind == ART_SEND) {
        if (w->delivery == NULL) {
            uint64_t limit = pn_link_remote_max_message_size(o->as.endpoint->link);
            if (limit && w->size > limit) {
                art_raise(art_delivery_error_ce, "Сообщение превышает max-message-size удалённого канала", "send", NULL, 0, false); return -1;
            }
            if (pn_link_credit(o->as.endpoint->link) <= 0) {
                return 0;
            }
            c->as.connection->sequence++;
            (void) snprintf(w->tag, sizeof(w->tag), "%llu", (unsigned long long) c->as.connection->sequence);
            w->delivery = pn_delivery(o->as.endpoint->link, pn_dtag(w->tag, strlen(w->tag)));
            if (w->delivery == NULL) {
                art_throw("Не удалось создать отправку");
                return -1;
            }
            if (w->transaction_id && !art_transaction_state(w->delivery, w->transaction_id, 0)) return -1;
            art_delivery_record(w->capture,w->delivery,"transferring",false,false,0);
        }
        if (!w->advanced) {
            ssize_t sent = pn_link_send(o->as.endpoint->link, w->bytes + w->offset, w->size - w->offset);
            if (sent < 0) {
                art_throw("Ошибка передачи сообщения в Proton");
                return -1;
            }
            w->offset += (size_t) sent;
            if (w->offset == w->size) {
                if (!pn_link_advance(o->as.endpoint->link)) {
                    art_throw("Не удалось завершить передачу сообщения");
                    return -1;
                }
                w->advanced = true;
                art_delivery_record(w->capture,w->delivery,"sent",false,false,0);
            }
        }
        if ((pn_delivery_remote_state(w->delivery) != 0 && pn_delivery_remote_state(w->delivery) != PN_RECEIVED) || pn_delivery_settled(w->delivery)) {
            uint64_t outcome = pn_delivery_remote_state(w->delivery);
            if (w->transaction_id && outcome == 0x34) outcome = art_transaction_outcome(w->delivery, w->transaction_id);
            if (w->expected == 0x33 && outcome == 0x33 && !art_transaction_declared(w->delivery, &w->declared_id)) outcome = 0;
            art_delivery_record(w->capture,w->delivery,"settled",true,outcome==0 || outcome==PN_RECEIVED,outcome);
            if (outcome != (w->expected ? w->expected : PN_ACCEPTED)) {
                pn_condition_t *condition = pn_disposition_condition(pn_delivery_remote(w->delivery));
                art_raise(art_delivery_error_ce, "Брокер отклонил доставку", "send",
                    pn_condition_get_name(condition), outcome, outcome == 0 || outcome == PN_RECEIVED);
                pn_delivery_settle(w->delivery);
                w->delivery = NULL;
                return -1;
            }
            pn_delivery_settle(w->delivery);
            w->delivery = NULL;
            return 1;
        }
        return 0;
    }
    if (w->kind == ART_RECEIVE) {
        pn_delivery_t *delivery = pn_link_current(o->as.endpoint->link);
        size_t pending;
        if (delivery == NULL || !pn_delivery_readable(delivery)) {
            return 0;
        }
        if (pn_delivery_aborted(delivery)) {
            pn_delivery_settle(delivery);
            o->as.endpoint->length = 0;
            art_raise(art_delivery_error_ce, "Отправитель прервал передачу сообщения", "receive", NULL, 0, false);
            return -1;
        }
        pending = pn_delivery_pending(delivery);
        if (pending > c->as.connection->max_message - o->as.endpoint->length) {
            pn_link_close(o->as.endpoint->link);
            o->failed = true;
            art_throw("Сообщение превышает ограничение 16 МиБ");
            return -1;
        }
        if (pending > 0) {
            ssize_t received;
            size_t needed = o->as.endpoint->length + pending;
            if (needed > o->as.endpoint->capacity) {
                size_t capacity = o->as.endpoint->capacity ? o->as.endpoint->capacity : 4096;
                while (capacity < needed) capacity = capacity > c->as.connection->max_message / 2 ? c->as.connection->max_message : capacity * 2;
                o->as.endpoint->buffer = o->as.endpoint->buffer ? erealloc(o->as.endpoint->buffer, capacity) : emalloc(capacity);
                o->as.endpoint->capacity = capacity;
            }
            received = pn_link_recv(o->as.endpoint->link, o->as.endpoint->buffer + o->as.endpoint->length, pending);
            if (received < 0) {
                art_throw("Ошибка чтения сообщения из Proton");
                return -1;
            }
            o->as.endpoint->length += (size_t) received;
        }
        if (!pn_delivery_partial(delivery) && pn_delivery_pending(delivery) == 0) {
            w->delivery = delivery;
            return 1;
        }
    }
    return 0;
}

/* Одинаковые события AMQP обрабатываются независимо от способа сетевого ввода-вывода. */
void art_network_event(art_object *c, art_wait *w, pn_event_t *event)
{
    pn_event_type_t type = pn_event_type(event);
    if (c->as.connection->observer && (type == PN_CONNECTION_REMOTE_OPEN || type == PN_SESSION_REMOTE_OPEN || type == PN_LINK_REMOTE_OPEN ||
        type == PN_LINK_FLOW || type == PN_CONNECTION_REMOTE_CLOSE || type == PN_SESSION_REMOTE_CLOSE ||
        type == PN_LINK_REMOTE_CLOSE || type == PN_LINK_REMOTE_DETACH || type == PN_TRANSPORT_ERROR || type == PN_TRANSPORT_CLOSED)) art_remote_refresh(c);
    if (type == PN_TRANSPORT_ERROR) {
        if (!(w->kind == ART_CLOSE && c->as.connection->remote_closed)) art_condition(c, pn_transport_condition(pn_event_transport(event)), "Ошибка транспорта");
    } else if (type == PN_CONNECTION_REMOTE_CLOSE) {
        c->as.connection->remote_closed = true;
        if (w->kind != ART_CLOSE) art_condition(c, pn_connection_remote_condition(pn_event_connection(event)), "Соединение закрыто");
        pn_connection_close(pn_event_connection(event));
    } else if (type == PN_SESSION_REMOTE_CLOSE &&
        (pn_session_state(pn_event_session(event)) & PN_LOCAL_CLOSED) == 0) {
        art_object *session = pn_session_get_context(pn_event_session(event));
        if (session) art_condition(session, pn_session_remote_condition(pn_event_session(event)), "Сессия закрыта");
        pn_session_close(pn_event_session(event));
    } else if ((type == PN_LINK_REMOTE_CLOSE || type == PN_LINK_REMOTE_DETACH) &&
        (pn_link_state(pn_event_link(event)) & PN_LOCAL_CLOSED) == 0 &&
        (pn_session_state(pn_link_session(pn_event_link(event))) & PN_LOCAL_CLOSED) == 0 &&
        c->as.connection->connection != NULL && (pn_connection_state(c->as.connection->connection) & PN_LOCAL_CLOSED) == 0) {
        art_object *link = pn_link_get_context(pn_event_link(event));
        if (link) art_condition(link, pn_link_remote_condition(pn_event_link(event)), "Канал закрыт");
        pn_link_close(pn_event_link(event));
    } else if (type == PN_TRANSPORT_CLOSED) {
        /* Proactor освободит всю иерархию после возврата пакета событий. */
        size_t index;
        art_operations_disconnect(c);
        art_invalidate_endpoints(c);
        if (w->kind == ART_SEND && w->delivery) { w->unknown = true; w->delivery = NULL; }
        if (w->kind == ART_BATCH) for (index = 0; index < w->count; index++) w->items[index].delivery = NULL;
        c->as.connection->connection = NULL;
        if (w->kind != ART_CLOSE && !c->failed) {
            c->failed = true;
            c->error = zend_string_init("Транспорт AMQP закрыт", sizeof("Транспорт AMQP закрыт") - 1, 0);
        }
    }
    if (type == PN_DELIVERY || type == PN_LINK_FLOW || type == PN_CONNECTION_REMOTE_OPEN || type == PN_LINK_REMOTE_CLOSE) w->activity = true;
}

/* Один таймер ограничивает всё ожидание, включая кредит и частичную передачу. */
int art_pump(art_object *c, art_wait *w, zend_long timeout)
{
    int result = 0;
    bool expired = false;
    uint64_t started = (uint64_t) pn_proactor_now_64();
    unsigned batches = 0;
    if (c->as.connection->websocket) return art_websocket_pump(c, w, timeout);
    if (timeout > 0) pn_proactor_set_timeout(c->as.connection->proactor, (pn_millis_t) timeout);
    if (c->as.connection->connection != NULL) pn_connection_wake(c->as.connection->connection);
    while (!expired) {
        pn_event_batch_t *batch;
        pn_event_t *event;
        result = art_progress(c, w);
        if (result != 0) {
            break;
        }
        if (timeout > 0 && (uint64_t) pn_proactor_now_64() - started >= (uint64_t) timeout) break;
        if (timeout == 0 && batches++ >= 64) break;
        batch = timeout == 0 ? pn_proactor_get(c->as.connection->proactor) : pn_proactor_wait(c->as.connection->proactor);
        if (!batch) break;
        while ((event = pn_event_batch_next(batch)) != NULL) {
            pn_event_type_t type = pn_event_type(event);
            if (type == PN_PROACTOR_TIMEOUT) {
                uint64_t elapsed = (uint64_t) pn_proactor_now_64() - started;
                expired = timeout > 0 && elapsed >= (uint64_t) timeout;
                if (!expired && timeout > 0) pn_proactor_set_timeout(c->as.connection->proactor, (pn_millis_t) ((uint64_t) timeout - elapsed));

            } else art_network_event(c, w, event);
        }
        result = art_progress(c, w);
        pn_proactor_done(c->as.connection->proactor, batch);
        if (result != 0) {
            break;
        }
    }
    if (timeout > 0) pn_proactor_cancel_timeout(c->as.connection->proactor);
    if (result < 0 && EG(exception) == NULL) {
        art_object *source = c->failed ? c : w->object;
        const char *phase = w->kind == ART_SEND ? "send" : w->kind == ART_BATCH ? "sendBatch" : w->kind == ART_RECEIVE ? "receive" : w->kind == ART_CLOSE ? "close" : w->kind == ART_POLL ? "poll" : "open";
        art_raise(c->failed ? art_connection_error_ce : art_link_error_ce, art_error_text(source), phase,
            source->condition ? ZSTR_VAL(source->condition) : NULL, 0,
            (w->kind == ART_SEND && (w->unknown || w->delivery != NULL)) || (w->kind == ART_BATCH && (w->active > 0 || w->unknown)));
    }
    return result;
}

/* Буферы потомков очищаются до освобождения нативных endpoint, пока context ещё доступен. */
void art_invalidate_endpoints(art_object *c)
{
    pn_link_t *link;
    if (!c->as.connection || !c->as.connection->connection) return;
    for (link = pn_link_head(c->as.connection->connection, 0); link; link = pn_link_next(link, 0)) {
        art_object *endpoint = pn_link_get_context(link);
        if (endpoint && endpoint->as.endpoint) {
            if (endpoint->as.endpoint->buffer) efree(endpoint->as.endpoint->buffer);
            endpoint->as.endpoint->buffer = NULL;
            endpoint->as.endpoint->length = 0;
            endpoint->as.endpoint->capacity = 0;
            endpoint->active = false;
        }
    }
}

void art_disconnect(art_object *c)
{
    art_remote_refresh(c);
    art_operations_disconnect(c);
    art_invalidate_endpoints(c);
    art_websocket_free(c);
    if (c->as.connection->proactor != NULL) {
        pn_proactor_free(c->as.connection->proactor);
        c->as.connection->proactor = NULL;
        c->as.connection->connection = NULL;
    }
    c->active = false;
    if (c->as.connection->ssl_domain) { pn_ssl_domain_free(c->as.connection->ssl_domain); c->as.connection->ssl_domain = NULL; }
    art_remote_destroy(c->as.connection->observer); c->as.connection->observer = NULL;
}
