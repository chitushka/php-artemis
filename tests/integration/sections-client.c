#include <proton/codec.h>
#include <proton/condition.h>
#include <proton/connection.h>
#include <proton/delivery.h>
#include <proton/event.h>
#include <proton/link.h>
#include <proton/proactor.h>
#include <proton/sasl.h>
#include <proton/session.h>
#include <proton/ssl.h>
#include <proton/terminus.h>
#include <proton/transport.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../peer/sections.h"

/* Самостоятельный сетевой клиент не использует API и кодек PHP-расширения. */
int main(int argc,char **argv)
{
    pn_proactor_t *proactor;pn_connection_t *connection;pn_transport_t *transport;pn_ssl_domain_t *tls;
    pn_link_t *link=NULL;char bytes[65536],address[1024];size_t length=0;bool sending,started=false,finished=false;int result=1;
    if(argc==4 && strcmp(argv[1],"fixture")==0){
        FILE *file;
        if(!section_test_fixture(bytes,sizeof(bytes),&length,argv[2],true) || !(file=fopen(argv[3],"wb")))return 2;
        if(fwrite(bytes,1,length,file)!=length){fclose(file);return 2;}return fclose(file)?2:0;
    }
    if(argc!=11)return 2;
    sending=strcmp(argv[1],"send")==0;
    if(sending && !section_test_fixture(bytes,sizeof(bytes),&length,argv[9],true))return 2;
    proactor=pn_proactor();connection=pn_connection();transport=pn_transport();tls=pn_ssl_domain(PN_SSL_MODE_CLIENT);
    if(!proactor || !connection || !transport || !tls)return 2;
    if(pn_ssl_domain_set_trusted_ca_db(tls,argv[8]) || pn_ssl_domain_set_peer_authentication(tls,PN_SSL_VERIFY_PEER_NAME,NULL) ||
        pn_ssl_init(pn_ssl(transport),tls,NULL) || pn_ssl_set_peer_hostname(pn_ssl(transport),"localhost"))return 2;
    pn_sasl_allowed_mechs(pn_sasl(transport),"PLAIN");pn_connection_set_user(connection,argv[4]);pn_connection_set_password(connection,argv[5]);
    pn_connection_set_hostname(connection,argv[6]);pn_connection_set_container(connection,"d12-independent-c");
    pn_proactor_addr(address,sizeof(address),argv[2],argv[3]);pn_proactor_set_timeout(proactor,15000);
    pn_proactor_connect2(proactor,connection,transport,address);
    while(!finished){
        pn_event_batch_t *batch=pn_proactor_wait(proactor);pn_event_t *event;
        while((event=pn_event_batch_next(batch))){
            switch(pn_event_type(event)){
                case PN_CONNECTION_INIT:{
                    pn_session_t *session=pn_session(connection);pn_terminus_t *terminus;
                    pn_connection_open(connection);pn_session_open(session);
                    link=sending?pn_sender(session,"d12-send"):pn_receiver(session,"d12-receive");
                    terminus=sending?pn_link_target(link):pn_link_source(link);pn_terminus_set_address(terminus,argv[7]);
                    if(strcmp(argv[2],"artemis")==0)(void)pn_data_put_symbol(pn_terminus_capabilities(terminus),pn_bytes(5,"queue"));
                    pn_link_open(link);if(!sending)pn_link_flow(link,1);break;
                }
                case PN_LINK_FLOW:
                    if(sending && !started && pn_link_credit(link)>0){
                        if(!pn_delivery(link,pn_dtag("d12-tag",7)) || pn_link_send(link,bytes,length)!=(ssize_t)length)goto done;
                        (void)pn_link_advance(link);started=true;
                    }break;
                case PN_DELIVERY:{
                    pn_delivery_t *delivery=pn_event_delivery(event);
                    if(sending && pn_delivery_updated(delivery)){
                        if(pn_delivery_remote_state(delivery)!=PN_ACCEPTED)goto done;
                        pn_delivery_settle(delivery);result=0;pn_connection_close(connection);
                    }else if(!sending && pn_delivery_readable(delivery)){
                        ssize_t n=pn_link_recv(link,bytes+length,sizeof(bytes)-length);
                        if(n>0)length+=(size_t)n;
                        if(pn_delivery_partial(delivery))break;
                        if(pn_delivery_aborted(delivery))goto done;
                        {
                            pn_data_t *data=pn_data(0);size_t pos=0;FILE *file;
                            if(!data)goto done;
                            while(pos<length){ssize_t used=pn_data_decode(data,bytes+pos,length-pos);if(used<=0){pn_data_free(data);goto done;}pos+=(size_t)used;pn_data_clear(data);}
                            pn_data_free(data);file=fopen(argv[10],"wb");if(!file)goto done;
                            if(fwrite(bytes,1,length,file)!=length){fclose(file);goto done;}if(fclose(file))goto done;
                        }
                        pn_delivery_update(delivery,PN_ACCEPTED);pn_delivery_settle(delivery);result=0;pn_connection_close(connection);
                    }break;
                }
                case PN_PROACTOR_TIMEOUT:goto done;
                case PN_TRANSPORT_ERROR:
                    fprintf(stderr,"%s\n",pn_condition_get_description(pn_transport_condition(pn_event_transport(event))));goto done;
                case PN_TRANSPORT_CLOSED:finished=true;break;
                case PN_CONNECTION_REMOTE_CLOSE:pn_connection_close(connection);break;
                case PN_LINK_REMOTE_CLOSE:case PN_SESSION_REMOTE_CLOSE:goto done;
                default:break;
            }
        }
        pn_proactor_done(proactor,batch);
    }
done:
    pn_proactor_disconnect(proactor,NULL);pn_proactor_free(proactor);pn_ssl_domain_free(tls);
    return result;
}
