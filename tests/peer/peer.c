#include <proton/codec.h>
#include <proton/condition.h>
#include <proton/connection.h>
#include <proton/delivery.h>
#include <proton/event.h>
#include <proton/link.h>
#include <proton/listener.h>
#include <proton/message.h>
#include <proton/netaddr.h>
#include <proton/proactor.h>
#include <proton/sasl.h>
#include <proton/session.h>
#include <proton/ssl.h>
#include <proton/terminus.h>
#include <proton/transport.h>
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "sections.h"

/* Управляемый партнёр воспроизводит последовательности кадров без настоящего брокера. */
typedef struct {
    pn_proactor_t *proactor;
    const char *mode;
    pn_delivery_t *pending;
    pn_link_t *sender;
    char encoded[4096];
    size_t size;
    int phase;
    unsigned sequence;
    pn_ssl_domain_t *tls;
    char incoming[16384];
    size_t incoming_length;
} peer;

static void send_message(peer *p, pn_link_t *link)
{
    char tag[32];
    pn_delivery_t *delivery;
    if (pn_link_credit(link) < 1 || p->phase != 0 || (p->size == 0 && strcmp(p->mode,"empty")!=0)) return;
    (void) snprintf(tag, sizeof(tag), "%u", ++p->sequence);
    delivery = pn_delivery(link, pn_dtag(tag, strlen(tag)));
    if (!delivery) exit(2);
    p->sender = link;
    if (strcmp(p->mode, "partial") == 0 || strcmp(p->mode, "abort") == 0) {
        if (pn_link_send(link, p->encoded, p->size / 2) < 0) exit(2);
        p->pending = delivery;
        p->phase = 1;
        pn_proactor_set_timeout(p->proactor, 250);
    } else {
        if (pn_link_send(link, p->encoded, p->size) < 0) exit(2);
        (void) pn_link_advance(link);
        if(strncmp(p->mode,"sections-",9)!=0 && strncmp(p->mode,"invalid-",8)!=0)pn_delivery_settle(delivery);
        p->phase = 2;
    }
}

static void handle(peer *p, pn_event_t *event)
{
    pn_connection_t *connection = pn_event_connection(event);
    pn_link_t *link = pn_event_link(event);
    switch (pn_event_type(event)) {
        case PN_LISTENER_OPEN: {
            char host[128], port[32];
            if (pn_netaddr_host_port(pn_listener_addr(pn_event_listener(event)), host,
                sizeof(host), port, sizeof(port)) != 0) exit(2);
            printf("%s\n", port);
            fflush(stdout);
            break;
        }
        case PN_LISTENER_ACCEPT: {
            pn_transport_t *transport = pn_transport();
            if (!transport) exit(2);
            pn_transport_set_server(transport);
            if (p->tls && pn_ssl_init(pn_ssl(transport), p->tls, NULL) != 0) exit(2);
            pn_sasl_allowed_mechs(pn_sasl(transport), "ANONYMOUS");
            if (strcmp(p->mode, "heartbeat") == 0) pn_transport_set_idle_timeout(transport, 500);
            pn_listener_accept2(pn_event_listener(event), pn_connection(), transport);
            break;
        }
        case PN_CONNECTION_REMOTE_OPEN:
            if (strcmp(p->mode, "neutral") == 0 && (!pn_connection_remote_hostname(connection) || strcmp(pn_connection_remote_hostname(connection), "test-vhost") != 0)) exit(2);
            pn_connection_set_container(connection, "artemis-test-peer");
            pn_connection_open(connection);
            if (strcmp(p->mode, "deny-open") == 0) {
                (void) pn_condition_set_name(pn_connection_condition(connection), "amqp:not-allowed");
                pn_connection_close(connection);
            }
            break;
        case PN_SESSION_REMOTE_OPEN:
            pn_session_open(pn_event_session(event));
            break;
        case PN_LINK_REMOTE_OPEN: {
            const char *address = pn_link_is_receiver(link)
                ? pn_terminus_get_address(pn_link_remote_target(link))
                : pn_terminus_get_address(pn_link_remote_source(link));
            if (strcmp(p->mode, "neutral") == 0) {
                pn_terminus_t *terminus = pn_link_is_receiver(link) ? pn_link_remote_target(link) : pn_link_remote_source(link);
                if (!address || strcmp(address, "overridden") != 0 || pn_data_size(pn_terminus_capabilities(terminus)) != 0 ||
                    pn_terminus_get_durability(terminus) != PN_CONFIGURATION || pn_terminus_get_expiry_policy(terminus) != PN_EXPIRE_NEVER ||
                    pn_terminus_get_timeout(terminus) != 17 || pn_terminus_is_dynamic(terminus)) exit(2);
            }
            (void) pn_terminus_copy(pn_link_source(link), pn_link_remote_source(link));
            (void) pn_terminus_copy(pn_link_target(link), pn_link_remote_target(link));
            if (strcmp(p->mode, "settled") == 0) pn_link_set_snd_settle_mode(link, PN_SND_SETTLED);
            if (strcmp(p->mode, "small-limit") == 0) pn_link_set_max_message_size(link, 64);
            pn_link_open(link);
            if (strncmp(p->mode, "tls-cbs", 7) == 0 && pn_link_is_sender(link)) p->sender = link;
            if (strcmp(p->mode, "drop-link") == 0) {
                pn_proactor_disconnect(p->proactor, NULL);
            } else if (strcmp(p->mode, "close-link") == 0 && address && strcmp(address, "bad") == 0) {
                (void) pn_condition_set_name(pn_link_condition(link), "amqp:unauthorized-access");
                (void) pn_condition_set_description(pn_link_condition(link), "test-denied");
                pn_link_close(link);
            } else if (pn_link_is_receiver(link) && strcmp(p->mode, "no-credit") != 0) {
                pn_link_flow(link, 1);
            }
            break;
        }
        case PN_LINK_FLOW:
            if (pn_link_is_sender(link)) send_message(p, link);
            break;
        case PN_DELIVERY: {
            pn_delivery_t *delivery = pn_event_delivery(event);
            if (pn_link_is_receiver(link) && pn_delivery_readable(delivery)) {
                char buffer[8192];
                size_t pending = pn_delivery_pending(delivery);
                while (pending > 0) {
                    size_t count = pending < sizeof(buffer) ? pending : sizeof(buffer);
                    ssize_t received = pn_link_recv(link, buffer, count);
                    if (received <= 0) exit(2);
                    if (strcmp(p->mode, "interop") == 0 || strncmp(p->mode, "sections-", 9) == 0 || strncmp(p->mode, "tx-", 3) == 0 || strncmp(p->mode, "tls-cbs", 7) == 0) {
                        if ((size_t) received > sizeof(p->incoming) - p->incoming_length) exit(2);
                        memcpy(p->incoming + p->incoming_length, buffer, (size_t) received);
                        p->incoming_length += (size_t) received;
                    }
                    pending = pn_delivery_pending(delivery);
                }
                if (strcmp(p->mode, "drop") == 0 || strcmp(p->mode, "unknown") == 0) {
                    pn_proactor_disconnect(p->proactor, NULL);
                } else if (!pn_delivery_partial(delivery)) {
                    if (strncmp(p->mode, "tls-cbs", 7) == 0) {
                        pn_message_t *request = pn_message(), *reply = pn_message();
                        pn_data_t *body, *properties;
                        pn_atom_t correlation;
                        if (!request || !reply || pn_message_decode(request, p->incoming, p->incoming_length) != 0) exit(2);
                        body = pn_message_body(request); pn_data_rewind(body);
                        if (!pn_data_next(body) || pn_data_type(body) != PN_STRING || pn_data_get_string(body).size != 10 ||
                            memcmp(pn_data_get_string(body).start, "test-token", 10) != 0 || !pn_message_get_reply_to(request)) exit(2);
                        correlation = pn_message_get_id(request);
                        if (strcmp(p->mode, "tls-cbs-correlation") == 0) correlation.u.as_bytes = pn_bytes(5, "wrong");
                        if (pn_message_set_correlation_id(reply, correlation) != 0) exit(2);
                        properties = pn_message_properties(reply);
                        if (pn_data_put_map(properties) != 0 || !pn_data_enter(properties) || pn_data_put_string(properties, pn_bytes(11, "status-code")) != 0 ||
                            pn_data_put_int(properties, strcmp(p->mode, "tls-cbs-denied") == 0 ? 401 : 202) != 0 || !pn_data_exit(properties)) exit(2);
                        p->size = sizeof(p->encoded);
                        if (pn_message_encode(reply, p->encoded, &p->size) != 0) exit(2);
                        pn_message_free(request); pn_message_free(reply); p->incoming_length = 0;
                        pn_delivery_update(delivery, PN_ACCEPTED); pn_delivery_settle(delivery);
                        p->phase = 0;
                        if (p->sender) send_message(p, p->sender);
                        break;
                    }
                    if (strncmp(p->mode, "tx-", 3) == 0) {
                        pn_message_t *command = pn_message();
                        pn_data_t *body, *state;
                        uint64_t descriptor;
                        if (!command || pn_message_decode(command, p->incoming, p->incoming_length) != 0) exit(2);
                        body = pn_message_body(command); pn_data_rewind(body);
                        if (!pn_data_next(body) || pn_data_type(body) != PN_DESCRIBED || !pn_data_enter(body) ||
                            !pn_data_next(body) || pn_data_type(body) != PN_ULONG) exit(2);
                        descriptor = pn_data_get_ulong(body); pn_message_free(command); p->incoming_length = 0;
                        if (descriptor == 0x31) {
                            state = pn_disposition_data(pn_delivery_local(delivery));
                            if (pn_data_put_list(state) != 0 || !pn_data_enter(state) ||
                                pn_data_put_binary(state, pn_bytes(7, "peer-id")) != 0 || !pn_data_exit(state)) exit(2);
                            pn_delivery_update(delivery, 0x33); pn_delivery_settle(delivery); pn_link_flow(link, 1);
                        } else if (descriptor == 0x32 && strcmp(p->mode, "tx-commit-unknown") == 0) {
                            pn_proactor_disconnect(p->proactor, NULL);
                        } else if (descriptor == 0x32) {
                            (void) pn_condition_set_name(pn_disposition_condition(pn_delivery_local(delivery)), "amqp:transaction:rollback");
                            pn_delivery_update(delivery, PN_REJECTED); pn_delivery_settle(delivery); pn_link_flow(link, 1);
                        } else exit(2);
                        break;
                    }
                    if(strncmp(p->mode,"sections-",9)==0){
                        if(p->incoming_length!=p->size || memcmp(p->incoming,p->encoded,p->size)!=0)exit(3);
                        puts("ROUNDTRIP");fflush(stdout);p->incoming_length=0;
                    }
                    if (strcmp(p->mode, "received") == 0) {
                        pn_delivery_update(delivery, PN_RECEIVED);
                        p->pending = delivery;
                        pn_proactor_set_timeout(p->proactor, 100);
                    } else {
                        uint64_t outcome = PN_ACCEPTED;
                        if (strcmp(p->mode, "interop") == 0) {
                            pn_message_t *decoded = pn_message();
                            pn_data_t *properties;
                            if (!decoded || pn_message_decode(decoded, p->incoming, p->incoming_length) != 0 || pn_message_get_id(decoded).type != PN_UUID) exit(2);
                            properties = pn_message_properties(decoded);
                            pn_data_rewind(properties);
                            if (!pn_data_next(properties) || !pn_data_enter(properties) || !pn_data_next(properties) ||
                                !pn_data_next(properties) || pn_data_type(properties) != PN_ULONG || pn_data_get_ulong(properties) != UINT64_MAX) outcome = PN_REJECTED;
                            pn_message_free(decoded); p->incoming_length = 0;
                        }
                        if (strcmp(p->mode, "rejected") == 0) outcome = PN_REJECTED;
                        if (strcmp(p->mode, "released") == 0) outcome = PN_RELEASED;
                        if (strcmp(p->mode, "modified") == 0) outcome = PN_MODIFIED;
                        if (strcmp(p->mode, "mixed") == 0) outcome = (++p->sequence % 3u) == 0 ? PN_REJECTED : PN_ACCEPTED;
                        if (outcome == PN_REJECTED) {
                            (void) pn_condition_set_name(pn_disposition_condition(pn_delivery_local(delivery)), "amqp:unauthorized-access");
                        }
                        pn_delivery_update(delivery, outcome);
                        pn_delivery_settle(delivery);
                        pn_link_flow(link, 1);
                    }
                }
            } else if (pn_link_is_sender(link) && pn_delivery_updated(delivery)) {
                if(strncmp(p->mode,"sections-",9)==0 || strncmp(p->mode,"invalid-",8)==0){
                    uint64_t expected=strncmp(p->mode,"invalid-",8)==0?PN_REJECTED:PN_ACCEPTED;
                    if(pn_delivery_remote_state(delivery)!=expected)exit(3);
                    puts(expected==PN_ACCEPTED?"ACCEPTED":"REJECTED");fflush(stdout);
                }
                pn_delivery_settle(delivery);
            }
            break;
        }
        case PN_PROACTOR_TIMEOUT:
            if (p->pending) {
                pn_link_t *owner_link = pn_delivery_link(p->pending);
                pn_connection_t *owner = pn_session_connection(pn_link_session(owner_link));
                if (strcmp(p->mode, "received") == 0) {
                    pn_delivery_update(p->pending, PN_ACCEPTED);
                    pn_delivery_settle(p->pending);
                    pn_link_flow(owner_link, 1);
                } else if (strcmp(p->mode, "abort") == 0) {
                    pn_delivery_abort(p->pending);
                    p->phase = 0;
                    p->mode = "normal";
                } else {
                    if (pn_link_send(p->sender, p->encoded + p->size / 2, p->size - p->size / 2) < 0) exit(2);
                    (void) pn_link_advance(p->sender);
                    pn_delivery_settle(p->pending);
                    p->phase = 2;
                }
                p->pending = NULL;
                pn_connection_wake(owner);
            }
            break;
        case PN_LINK_REMOTE_CLOSE:
        case PN_LINK_REMOTE_DETACH:
            pn_link_close(link);
            break;
        case PN_SESSION_REMOTE_CLOSE:
            pn_session_close(pn_event_session(event));
            break;
        case PN_CONNECTION_REMOTE_CLOSE:
            if (strcmp(p->mode, "close-timeout") != 0) pn_connection_close(connection);
            break;
        default:
            break;
    }
}

int main(int argc, char **argv)
{
    peer p;
    pn_message_t *message;
    memset(&p, 0, sizeof(p));
    p.mode = argc > 1 ? argv[1] : "normal";
    p.proactor = pn_proactor();
    if (strncmp(p.mode, "tls", 3) == 0) {
        char cert[1024], key[1024], ca[1024];
        const char *directory = getenv("ARTEMIS_TLS_FIXTURES");
        if (!directory) return 2;
        (void) snprintf(cert, sizeof(cert), "%s/%s", directory, strcmp(p.mode, "tls-expired") == 0 ? "expired.crt" : "server.crt");
        (void) snprintf(key, sizeof(key), "%s/server.key", directory);
        (void) snprintf(ca, sizeof(ca), "%s/ca.crt", directory);
        p.tls = pn_ssl_domain(PN_SSL_MODE_SERVER);
        if (!p.tls || pn_ssl_domain_set_credentials(p.tls, cert, key, NULL) != 0) return 2;
        if (strcmp(p.mode, "tls-mtls") == 0 &&
            (pn_ssl_domain_set_trusted_ca_db(p.tls, ca) != 0 ||
            pn_ssl_domain_set_peer_authentication(p.tls, PN_SSL_VERIFY_PEER, ca) != 0)) return 2;
    }
    message = pn_message();
    if (!p.proactor || !message) return 2;
    (void) pn_message_set_inferred(message, true);
    if (strcmp(p.mode, "interop") == 0) {
        pn_atom_t identifier;
        unsigned i;
        pn_data_t *body = pn_message_body(message), *properties = pn_message_properties(message);
        memset(&identifier, 0, sizeof(identifier)); identifier.type = PN_UUID;
        for (i = 0; i < 16; i++) identifier.u.as_uuid.bytes[i] = (char) i;
        if (pn_message_set_id(message, identifier) != 0) return 2;
        (void) pn_message_set_inferred(message, false);
        if (pn_data_put_list(body) != 0 || !pn_data_enter(body) ||
            pn_data_put_string(body, pn_bytes(8, "proton-c")) != 0 || pn_data_put_ulong(body, UINT64_MAX) != 0 ||
            pn_data_put_binary(body, pn_bytes(2, "\x00\xff")) != 0 || !pn_data_exit(body) ||
            pn_data_put_map(properties) != 0 || !pn_data_enter(properties) ||
            pn_data_put_string(properties, pn_bytes(7, "maximum")) != 0 || pn_data_put_ulong(properties, UINT64_MAX) != 0 || !pn_data_exit(properties)) return 2;
    } else if (pn_data_put_binary(pn_message_body(message), pn_bytes(10, "fragmented")) != 0) return 2;
    if (strcmp(p.mode, "unsupported-property") == 0) {
        pn_data_t *properties = pn_message_properties(message);
        if (pn_data_put_map(properties) != 0 || !pn_data_enter(properties) ||
            pn_data_put_string(properties, pn_bytes(4, "time")) != 0 || pn_data_put_timestamp(properties, 123) != 0 || !pn_data_exit(properties)) return 2;
    }
    p.size = sizeof(p.encoded);
    if (pn_message_encode(message, p.encoded, &p.size) != 0) return 2;
    if (strcmp(p.mode, "multiple-body") == 0) {
        static const char section[] = "\x00\x53\x75\xa0\x01x";
        if (sizeof(section) - 1 > sizeof(p.encoded) - p.size) return 2;
        memcpy(p.encoded + p.size, section, sizeof(section) - 1);
        p.size += sizeof(section) - 1;
    }
    pn_message_free(message);
    if(strncmp(p.mode,"sections-",9)==0 && !section_test_fixture(p.encoded,sizeof(p.encoded),&p.size,p.mode+9,false))return 2;
    if(strcmp(p.mode,"invalid-application")==0){static const char bad[]="\x00\x53\x74\xc1\x05\x02\xa1\x01x\x45";memcpy(p.encoded,bad,sizeof(bad)-1);p.size=sizeof(bad)-1;}
    if(strcmp(p.mode,"invalid-header")==0){static const char bad[]="\x00\x53\x70\xc0\x02\x01\x43";memcpy(p.encoded,bad,sizeof(bad)-1);p.size=sizeof(bad)-1;}
    if(strcmp(p.mode,"empty")==0)p.size=0;
    if (strncmp(p.mode, "tls-cbs", 7) == 0) p.size = 0;
    pn_proactor_listen(p.proactor, pn_listener(), "127.0.0.1:0", 8);
    for (;;) {
        pn_event_batch_t *batch = pn_proactor_wait(p.proactor);
        pn_event_t *event;
        while ((event = pn_event_batch_next(batch)) != NULL) handle(&p, event);
        pn_proactor_done(p.proactor, batch);
    }
}
