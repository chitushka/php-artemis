#include "artemis_core.h"

static void art_info_number(zval *row,const char *name,uint64_t number,const char *type)
{
    char text[32];zval node;
    (void)snprintf(text,sizeof(text),"%llu",(unsigned long long)number);
    array_init(&node);add_assoc_string(&node,"type",type);add_assoc_string(&node,"value",text);add_assoc_zval(row,name,&node);
}
static void art_info_data(zval *row,const char *name,pn_data_t *data)
{
    zval value;size_t nodes=0;ZVAL_UNDEF(&value);if(!data){add_assoc_null(row,name);return;}pn_data_rewind(data);
    if(pn_data_next(data)){
        if(art_typed_from_data(data,&value,0,&nodes)){add_assoc_zval(row,name,&value);return;}
        if(!Z_ISUNDEF(value))zval_ptr_dtor(&value);
    }
    add_assoc_null(row,name);
}
static void art_info_disposition(zval *row,const char *name,pn_disposition_t *disposition)
{
    zval info,condition;pn_condition_t *error=pn_disposition_condition(disposition);const char *text;
    array_init(&info);art_info_number(&info,"type",pn_disposition_type(disposition),"ulong");
    art_info_number(&info,"sectionNumber",pn_disposition_get_section_number(disposition),"uint");
    art_info_number(&info,"sectionOffset",pn_disposition_get_section_offset(disposition),"ulong");
    add_assoc_bool(&info,"failed",pn_disposition_is_failed(disposition));add_assoc_bool(&info,"undeliverable",pn_disposition_is_undeliverable(disposition));
    art_info_data(&info,"data",pn_disposition_data(disposition));art_info_data(&info,"annotations",pn_disposition_annotations(disposition));
    array_init(&condition);text=pn_condition_get_name(error);if(text)add_assoc_string(&condition,"name",text);else add_assoc_null(&condition,"name");
    text=pn_condition_get_description(error);if(text)add_assoc_string(&condition,"description",text);else add_assoc_null(&condition,"description");
    art_info_data(&condition,"info",pn_condition_info(error));add_assoc_zval(&info,"condition",&condition);add_assoc_zval(row,name,&info);
}
static void art_info_publish(art_object *o,zval *info)
{
    zval copy;
    if(!Z_ISUNDEF(o->refs[ART_REF_REMOTE]))zval_ptr_dtor(&o->refs[ART_REF_REMOTE]);
    ZVAL_COPY_VALUE(&o->refs[ART_REF_REMOTE],info);
    if(!Z_ISUNDEF(o->refs[ART_REF_PAYLOAD]) && Z_TYPE(o->refs[ART_REF_PAYLOAD])==IS_OBJECT && Z_OBJCE(o->refs[ART_REF_PAYLOAD])==art_message_ce){
        art_object *message=ART_OBJ(&o->refs[ART_REF_PAYLOAD]);
        if(!Z_ISUNDEF(message->refs[ART_REF_REMOTE]))zval_ptr_dtor(&message->refs[ART_REF_REMOTE]);
        ZVAL_COPY(&copy,&o->refs[ART_REF_REMOTE]);ZVAL_COPY_VALUE(&message->refs[ART_REF_REMOTE],&copy);
    }
}
void art_delivery_record(art_object *o,pn_delivery_t *native,const char *phase,bool settled,bool unknown,uint64_t outcome)
{
    zval info,format;bool outgoing;
    if(!o)return;
    outgoing=o->as.delivery->outgoing;array_init(&info);
    add_assoc_string(&info,"direction",outgoing?"outgoing":"incoming");add_assoc_string(&info,"phase",phase);
    add_assoc_string(&info,"source","proton-api");add_assoc_bool(&info,"localSettled",settled);add_assoc_bool(&info,"outcomeUnknown",unknown);
    array_init(&format);add_assoc_string(&format,"status",outgoing?"available":"unavailable");
    add_assoc_string(&format,"source",outgoing?"local":"proton-api-no-message-format");
    if(outgoing)art_info_number(&format,"value",0,"uint");else add_assoc_null(&format,"value");add_assoc_zval(&info,"messageFormat",&format);
    if(!outgoing && native && !Z_ISUNDEF(o->refs[ART_REF_PARENT])) {
        zval transfer,*source,*old,*fields,*field,*node,*wrapper;
        art_remote_delivery(ART_OBJ(&o->refs[ART_REF_PARENT]),native,&transfer);source=art_typed_member(&transfer,"source");old=art_typed_member(&o->refs[ART_REF_REMOTE],"transfer");
        if(source && Z_TYPE_P(source)==IS_STRING && !zend_string_equals_literal(Z_STR_P(source),"wire") && old){zval_ptr_dtor(&transfer);ZVAL_COPY(&transfer,old);}
        fields=art_typed_member(&transfer,"fields");field=art_typed_member(fields,"message-format");node=art_typed_member(field,"effective");if(!node)node=art_typed_member(field,"value");
        source=art_typed_member(&transfer,"source");wrapper=art_typed_member(&info,"messageFormat");
        if(source && Z_TYPE_P(source)==IS_STRING && zend_string_equals_literal(Z_STR_P(source),"wire") && art_typed_is(node,"uint")){
            zval copy;add_assoc_string(wrapper,"status","available");add_assoc_string(wrapper,"source","wire");ZVAL_COPY(&copy,node);add_assoc_zval(wrapper,"value",&copy);
        }
        add_assoc_zval(&info,"transfer",&transfer);
    }
    if(native){
        pn_delivery_tag_t tag=pn_delivery_tag(native);add_assoc_stringl(&info,"tag",tag.start?tag.start:"",tag.size);
        add_assoc_bool(&info,"remoteSettled",pn_delivery_settled(native));add_assoc_bool(&info,"buffered",pn_delivery_buffered(native));
        art_info_number(&info,"localState",pn_delivery_local_state(native),"ulong");art_info_number(&info,"remoteState",pn_delivery_remote_state(native),"ulong");
        art_info_disposition(&info,"local",pn_delivery_local(native));art_info_disposition(&info,"remote",pn_delivery_remote(native));
        if(!outcome){uint64_t state=pn_delivery_remote_state(native);if(state>=PN_ACCEPTED && state<=PN_MODIFIED)outcome=state;}
    }else{
        add_assoc_null(&info,"tag");add_assoc_null(&info,"remoteSettled");add_assoc_null(&info,"buffered");
        art_info_number(&info,"localState",0,"ulong");art_info_number(&info,"remoteState",0,"ulong");add_assoc_null(&info,"local");add_assoc_null(&info,"remote");
    }
    if(outcome)art_info_number(&info,"outcome",outcome,"ulong");else add_assoc_null(&info,"outcome");
    art_info_publish(o,&info);
}
void art_delivery_failed(art_object *o,bool unknown)
{
    if(!o || Z_ISUNDEF(o->refs[ART_REF_REMOTE]))return;
    {zval *phase=art_typed_member(&o->refs[ART_REF_REMOTE],"phase");if(phase && Z_TYPE_P(phase)==IS_STRING && zend_string_equals_literal(Z_STR_P(phase),"settled"))return;}
    {zval info;ZVAL_COPY(&info,&o->refs[ART_REF_REMOTE]);SEPARATE_ARRAY(&info);add_assoc_string(&info,"phase",unknown?"unknown":"not-sent");
    add_assoc_bool(&info,"outcomeUnknown",unknown);art_info_publish(o,&info);}
}
void art_delivery_prepare(zval *sender,art_object *message,zval *output)
{
    art_object *o,*s=ART_OBJ(sender);zval copy;
    object_init_ex(output,art_delivery_ce);o=ART_OBJ(output);o->as.delivery->outgoing=true;o->as.delivery->settled=true;
    art_message_snapshot(message,&o->refs[ART_REF_PAYLOAD]);art_delivery_record(o,NULL,"prepared",false,false,0);
    if(!Z_ISUNDEF(s->refs[ART_REF_CAPTURE]))zval_ptr_dtor(&s->refs[ART_REF_CAPTURE]);
    ZVAL_COPY(&copy,output);ZVAL_COPY_VALUE(&s->refs[ART_REF_CAPTURE],&copy);
}
/** Возвращает последний доступный снимок tag, формата, disposition и settlement без сетевого ожидания. */
PHP_METHOD(Artemis_Delivery,getInfo)
{
    art_object *o=ART_OBJ(ZEND_THIS);ZEND_PARSE_PARAMETERS_NONE();
    if(Z_ISUNDEF(o->refs[ART_REF_REMOTE])){art_throw("Метаданные Delivery не инициализированы");return;}
    if(!o->as.delivery->outgoing && !o->as.delivery->settled && !Z_ISUNDEF(o->refs[ART_REF_PARENT]) && !Z_ISUNDEF(o->refs[ART_REF_ROOT])){
        art_object *c=ART_OBJ(&o->refs[ART_REF_ROOT]),*parent=ART_OBJ(&o->refs[ART_REF_PARENT]);
        if(c->active && c->as.connection && c->as.connection->connection && parent->as.endpoint && parent->as.endpoint->link && o->as.delivery->delivery)art_delivery_record(o,o->as.delivery->delivery,"received",false,false,0);
    }
    RETURN_ZVAL(&o->refs[ART_REF_REMOTE],1,0);
}
/** Возвращает Delivery последней подготовленной отправки через этот Sender либо null. */
PHP_METHOD(Artemis_Sender,getLastDelivery){ZEND_PARSE_PARAMETERS_NONE();if(!Z_ISUNDEF(ART_OBJ(ZEND_THIS)->refs[ART_REF_CAPTURE]))RETURN_ZVAL(&ART_OBJ(ZEND_THIS)->refs[ART_REF_CAPTURE],1,0);RETURN_NULL();}
/** Возвращает Delivery конкретной sendAsync, в том числе до завершения, либо null для приёма. */
PHP_METHOD(Artemis_Operation,getDelivery){ZEND_PARSE_PARAMETERS_NONE();if(!Z_ISUNDEF(ART_OBJ(ZEND_THIS)->refs[ART_REF_CAPTURE]))RETURN_ZVAL(&ART_OBJ(ZEND_THIS)->refs[ART_REF_CAPTURE],1,0);RETURN_NULL();}
/** Возвращает сохранённые метаданные доставки Message либо пустой массив для локального сообщения. */
PHP_METHOD(Artemis_Message,getDeliveryInfo){ZEND_PARSE_PARAMETERS_NONE();if(!Z_ISUNDEF(ART_OBJ(ZEND_THIS)->refs[ART_REF_REMOTE]))RETURN_ZVAL(&ART_OBJ(ZEND_THIS)->refs[ART_REF_REMOTE],1,0);array_init(return_value);}
