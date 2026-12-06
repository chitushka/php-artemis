#include "artemis_core.h"
#include "Zend/zend_smart_str.h"

/* Проверка до Proton исключает размножение общей большой PHP-строки тысячами копий дерева. */
static bool art_legacy_measure(zval *value,unsigned depth,size_t *nodes,size_t *bytes)
{
    zval *child;zend_string *key;
    if(depth>16 || !*nodes)return false;
    (*nodes)--;ZVAL_DEREF(value);
    if(Z_TYPE_P(value)==IS_OBJECT){zval rv;if(!instanceof_function(Z_OBJCE_P(value),art_value_ce))return false;value=art_read(art_value_ce,value,"value",&rv);}
    if(Z_TYPE_P(value)==IS_STRING){if(Z_STRLEN_P(value)>*bytes)return false;*bytes-=Z_STRLEN_P(value);}
    else if(Z_TYPE_P(value)==IS_ARRAY){
        ZEND_HASH_FOREACH_STR_KEY_VAL(Z_ARRVAL_P(value),key,child){
            if(key){if(!*nodes || ZSTR_LEN(key)>*bytes)return false;(*nodes)--;*bytes-=ZSTR_LEN(key);}
            if(!art_legacy_measure(child,depth+1,nodes,bytes))return false;
        }ZEND_HASH_FOREACH_END();
    }
    return true;
}
bool art_message_legacy_size(zval *value)
{
    size_t nodes=4096,bytes=ART_MAX_MESSAGE;
    if(art_legacy_measure(value,0,&nodes,&bytes))return true;
    art_throw("Превышены пределы размера, глубины или числа значений сообщения");return false;
}

static bool art_message_wire(art_object *o)
{
    char *bytes=NULL;size_t capacity=0,length=0;
    if(o->message_wire)return true;
    if(!art_encode(o->as.message,ART_MAX_MESSAGE,&bytes,&capacity,&length)){if(bytes)efree(bytes);return false;}
    o->message_wire=zend_string_init(bytes,length,0);efree(bytes);return true;
}
zend_string *art_message_current(art_object *o){return art_message_wire(o)?o->message_wire:NULL;}
bool art_message_native(art_object *o)
{
    if(!o->native_dirty)return true;
    pn_message_clear(o->as.message);
    if(ZSTR_LEN(o->message_wire) && pn_message_decode(o->as.message,ZSTR_VAL(o->message_wire),ZSTR_LEN(o->message_wire))!=0){art_throw("Сообщение недоступно через совместимое представление Proton");return false;}
    o->native_dirty=false;return true;
}
bool art_message_import(art_object *o,const char *bytes,size_t length,bool received)
{
    zval sections;bool valid;
    if(length>ART_MAX_MESSAGE)return false;
    valid=art_sections_decode(bytes,length,&sections);
    if(valid){zval *row;o->property_count=0;ZEND_HASH_FOREACH_VAL(Z_ARRVAL(sections),row){zval *name=art_typed_member(row,"name");if(zend_string_equals_literal(Z_STR_P(name),"application-properties")){zval *pairs=art_typed_member(art_typed_member(row,"value"),"value");o->property_count=zend_hash_num_elements(Z_ARRVAL_P(pairs));}}ZEND_HASH_FOREACH_END();}
    zval_ptr_dtor(&sections);
    if(!valid)return false;
    if(o->message_wire)zend_string_release(o->message_wire);
    o->message_wire=zend_string_init(bytes,length,0);o->native_dirty=true;
    if(received){if(o->received_wire)zend_string_release(o->received_wire);o->received_wire=zend_string_copy(o->message_wire);}
    return true;
}
bool art_message_encode(art_object *o,size_t limit,char **buffer,size_t *capacity,size_t *length)
{
    if(!art_message_wire(o))return false;
    *length=ZSTR_LEN(o->message_wire);
    if(*length>limit){art_throw("Закодированное сообщение превышает установленный лимит");return false;}
    if(*capacity<*length || !*buffer){*capacity=*length?*length:1;*buffer=*buffer?erealloc(*buffer,*capacity):emalloc(*capacity);}
    if(*length)memcpy(*buffer,ZSTR_VAL(o->message_wire),*length);
    if(o->prepared_wire)zend_string_release(o->prepared_wire);
    o->prepared_wire=zend_string_copy(o->message_wire);return true;
}
void art_message_snapshot(art_object *o,zval *output)
{
    art_object *copy;
    object_init_ex(output,art_message_ce);copy=ART_OBJ(output);
    copy->message_wire=zend_string_copy(o->prepared_wire?o->prepared_wire:o->message_wire);copy->native_dirty=true;
    copy->prepared_wire=zend_string_copy(copy->message_wire);
    if (!Z_ISUNDEF(o->refs[ART_REF_REMOTE])) ZVAL_COPY(&copy->refs[ART_REF_REMOTE], &o->refs[ART_REF_REMOTE]);
}
static unsigned art_section_number(zend_string *name)
{
    unsigned id;
    for(id=0x70;id<=0x78;id++)if(ZSTR_LEN(name)==strlen(art_wire_section_name(id)) && memcmp(ZSTR_VAL(name),art_wire_section_name(id),ZSTR_LEN(name))==0)return id;
    return 0;
}
static void art_null_node(zval *node)
{
    array_init(node);add_assoc_string(node,"type","null");add_assoc_null(node,"value");
}
static bool art_message_sections(art_object *o,zval *sections)
{
    if(!art_message_wire(o)){array_init(sections);return false;}
    if(!art_sections_decode(ZSTR_VAL(o->message_wire),ZSTR_LEN(o->message_wire),sections)){art_throw("Невозможно прочитать секции сообщения");return false;}return true;
}

/* Меняется только целевая секция: остальные байты, включая подписи bare message, не перекодируются. */
static bool art_message_replace(art_object *o,unsigned target,zval *replacement)
{
    zval sections,*row,one;smart_str bytes={0};zend_string *insert=NULL;bool placed=false;
    bool body=target>=0x75 && target<=0x77;
    if(!art_message_sections(o,&sections)){zval_ptr_dtor(&sections);return false;}
    if(replacement) {
        zval copy;array_init(&one);ZVAL_COPY(&copy,replacement);add_next_index_zval(&one,&copy);insert=art_sections_encode(&one);zval_ptr_dtor(&one);
        if(!insert){zval_ptr_dtor(&sections);return false;}
    }
    ZEND_HASH_FOREACH_VAL(Z_ARRVAL(sections),row) {
        zval *name=art_typed_member(row,"name"),*encoded=art_typed_member(row,"encoded");unsigned id=art_section_number(Z_STR_P(name));
        bool matches=body?id>=0x75 && id<=0x77:id==target;
        if(!placed && (matches || id>target)){if(insert)smart_str_append(&bytes,insert);placed=true;}
        if(!matches)smart_str_append(&bytes,Z_STR_P(encoded));
    } ZEND_HASH_FOREACH_END();
    if(!placed && insert)smart_str_append(&bytes,insert);
    if(insert)zend_string_release(insert);
    zval_ptr_dtor(&sections);smart_str_0(&bytes);
    if(!bytes.s)bytes.s=zend_string_init("",0,0);
    if(ZSTR_LEN(bytes.s)>ART_MAX_MESSAGE || !art_wire_validate(ZSTR_VAL(bytes.s),ZSTR_LEN(bytes.s),4096,16)){smart_str_free(&bytes);return false;}
    zend_string_release(o->message_wire);o->message_wire=bytes.s;o->native_dirty=true;return true;
}

/* Совместимые setters используют Proton только для нового значения, сохраняя неизвестные поля исходника. */
bool art_message_patch(art_object *o,unsigned section,int field)
{
    pn_data_t *data;zval node,row,sections,*old_row;size_t nodes=0;unsigned actual=section;bool valid;
    if(!o->message_wire)return true;
    data=pn_data(0);if(!data)return false;
    if(field>=0) {
        if(section==0x70) {
            if(field==0)(void)pn_data_put_bool(data,pn_message_is_durable(o->as.message));
            else if(field==1)(void)pn_data_put_ubyte(data,pn_message_get_priority(o->as.message));
            else (void)pn_data_put_uint(data,(uint32_t)pn_message_get_ttl(o->as.message));
        } else if(field==0 || field==5) (void)pn_data_put_atom(data,field==0?pn_message_get_id(o->as.message):pn_message_get_correlation_id(o->as.message));
        else {
            const char *text=field==2?pn_message_get_address(o->as.message):field==3?pn_message_get_subject(o->as.message):field==4?pn_message_get_reply_to(o->as.message):pn_message_get_content_type(o->as.message);
            if(field==6)(void)pn_data_put_symbol(data,pn_bytes(text?strlen(text):0,text?text:""));
            else (void)pn_data_put_string(data,pn_bytes(text?strlen(text):0,text?text:""));
        }
    } else {
        pn_data_t *source=section==0x74?pn_message_properties(o->as.message):section==0x72?pn_message_annotations(o->as.message):pn_message_body(o->as.message);
        (void)pn_data_copy(data,source);
        if(section==0x75){pn_data_rewind(data);if(pn_data_next(data))actual=pn_message_is_inferred(o->as.message)?(pn_data_type(data)==PN_BINARY?0x75:0x76):0x77;}
    }
    pn_data_rewind(data);ZVAL_UNDEF(&node);valid=pn_data_next(data) && art_typed_from_data(data,&node,0,&nodes);pn_data_free(data);
    if(!valid){if(!Z_ISUNDEF(node))zval_ptr_dtor(&node);return false;}
    if(field>=0) {
        zval list,values;array_init(&list);add_assoc_string(&list,"type","list");array_init(&values);
        if(!art_message_sections(o,&sections)){zval_ptr_dtor(&sections);zval_ptr_dtor(&node);zval_ptr_dtor(&list);zval_ptr_dtor(&values);return false;}
        ZEND_HASH_FOREACH_VAL(Z_ARRVAL(sections),old_row) {
            zval *name=art_typed_member(old_row,"name");
            if(art_section_number(Z_STR_P(name))==section) {
                zval *old_values=art_typed_member(art_typed_member(old_row,"value"),"value"),*child;
                ZEND_HASH_FOREACH_VAL(Z_ARRVAL_P(old_values),child){zval copy;ZVAL_COPY(&copy,child);add_next_index_zval(&values,&copy);}ZEND_HASH_FOREACH_END();break;
            }
        } ZEND_HASH_FOREACH_END();
        while(zend_hash_num_elements(Z_ARRVAL(values))<=(uint32_t)field){zval empty;art_null_node(&empty);add_next_index_zval(&values,&empty);}
        zend_hash_index_update(Z_ARRVAL(values),(zend_ulong)field,&node);
        add_assoc_zval(&list,"value",&values);ZVAL_COPY_VALUE(&node,&list);zval_ptr_dtor(&sections);
    }
    array_init(&row);add_assoc_string(&row,"name",art_wire_section_name(actual));add_assoc_zval(&row,"value",&node);
    valid=art_message_replace(o,actual,&row);zval_ptr_dtor(&row);
    o->native_dirty=!valid;
    if(!valid && !EG(exception))art_throw("Невозможно обновить секцию сообщения");
    return valid;
}
bool art_message_single_body(art_object *o)
{
    art_wire_section *spans;size_t count=0,i,bodies=0;bool valid;
    if(!o->message_wire)return true;
    spans=ecalloc(4096,sizeof(*spans));valid=art_wire_split(ZSTR_VAL(o->message_wire),ZSTR_LEN(o->message_wire),4096,16,spans,4096,&count);
    if(valid)for(i=0;i<count;i++)if(spans[i].id>=0x75 && spans[i].id<=0x77)bodies++;
    efree(spans);
    if(!valid || bodies>1){art_throw("Для многосекционного тела используйте getSections");return false;}return true;
}
bool art_message_cstring(art_object *o,int field)
{
    zval sections,*row;bool valid=true;
    if(!o->message_wire)return true;
    if(!art_message_sections(o,&sections)){zval_ptr_dtor(&sections);return false;}
    ZEND_HASH_FOREACH_VAL(Z_ARRVAL(sections),row){
        zval *name=art_typed_member(row,"name");
        if(zend_string_equals_literal(Z_STR_P(name),"properties")){
            zval *values=art_typed_member(art_typed_member(row,"value"),"value"),*node=zend_hash_index_find(Z_ARRVAL_P(values),(zend_ulong)field),*value=art_typed_member(node,"value");
            if(value && Z_TYPE_P(value)==IS_STRING && memchr(Z_STRVAL_P(value),0,Z_STRLEN_P(value)))valid=false;
            break;
        }
    }ZEND_HASH_FOREACH_END();
    zval_ptr_dtor(&sections);if(!valid)art_throw("Поле с NUL доступно через типизированные свойства");return valid;
}

/** Возвращает упорядоченные типизированные секции вместе с их точными кодированными байтами. */
PHP_METHOD(Artemis_Message,getSections)
{
    ZEND_PARSE_PARAMETERS_NONE();
    if(!art_message_sections(ART_OBJ(ZEND_THIS),return_value) && !EG(exception))art_throw("Невозможно прочитать секции сообщения");
}
/** Атомарно заменяет все секции; каждое значение задаётся деревом type/value. */
PHP_METHOD(Artemis_Message,setSections)
{
    zval *sections=NULL;zend_string *bytes;art_object *o=ART_OBJ(ZEND_THIS);
    ZEND_PARSE_PARAMETERS_START(1,1) Z_PARAM_ARRAY(sections) ZEND_PARSE_PARAMETERS_END();
    bytes=art_sections_encode(sections);
    if(!bytes){art_throw("Некорректные типы, порядок, ключи или пределы секций AMQP");return;}
    if(o->message_wire)zend_string_release(o->message_wire);
    o->message_wire=bytes;o->native_dirty=true;
    RETURN_ZVAL(ZEND_THIS,1,0);
}
/** Возвращает status=absent/present и все вхождения секции с указанным именем. */
PHP_METHOD(Artemis_Message,getSection)
{
    zend_string *name=NULL;zval sections,values,*row;unsigned id;
    ZEND_PARSE_PARAMETERS_START(1,1) Z_PARAM_STR(name) ZEND_PARSE_PARAMETERS_END();
    id=art_section_number(name);if(!id){art_throw("Неизвестная секция AMQP");return;}
    if(!art_message_sections(ART_OBJ(ZEND_THIS),&sections)){zval_ptr_dtor(&sections);return;}
    array_init(return_value);array_init(&values);
    ZEND_HASH_FOREACH_VAL(Z_ARRVAL(sections),row){zval *item=art_typed_member(row,"name");if(zend_string_equals(Z_STR_P(item),name)){zval copy;ZVAL_COPY(&copy,row);add_next_index_zval(&values,&copy);}}ZEND_HASH_FOREACH_END();
    add_assoc_string(return_value,"status",zend_hash_num_elements(Z_ARRVAL(values))?"present":"absent");add_assoc_zval(return_value,"sections",&values);zval_ptr_dtor(&sections);
}
/** Заменяет секцию; null удаляет её, замена тела удаляет прежние секции всех форм тела. */
PHP_METHOD(Artemis_Message,setSection)
{
    zend_string *name=NULL;zval *value=NULL,row;unsigned id;bool valid;
    ZEND_PARSE_PARAMETERS_START(2,2) Z_PARAM_STR(name) Z_PARAM_ARRAY_EX(value,1,0) ZEND_PARSE_PARAMETERS_END();
    id=art_section_number(name);if(!id){art_throw("Неизвестная секция AMQP");return;}
    array_init(&row);add_assoc_str(&row,"name",zend_string_copy(name));
    if(value){zval copy;ZVAL_COPY(&copy,value);add_assoc_zval(&row,"value",&copy);}
    valid=art_message_replace(ART_OBJ(ZEND_THIS),id,value?&row:NULL);zval_ptr_dtor(&row);
    if(!valid){if(!EG(exception))art_throw("Некорректное значение секции AMQP");return;}
    RETURN_ZVAL(ZEND_THIS,1,0);
}
static void art_message_fields(INTERNAL_FUNCTION_PARAMETERS,unsigned id,bool write)
{
    size_t count,i;const char *const *names=art_message_field_names(id,&count);art_object *o=ART_OBJ(ZEND_THIS);
    zval *fields=NULL,sections,*row,*list=NULL;
    if(write) {
        zval values,node,replacement;zend_string *key;zval *field;size_t last=0;bool valid=true;
        ZEND_PARSE_PARAMETERS_START(1,1) Z_PARAM_ARRAY(fields) ZEND_PARSE_PARAMETERS_END();
        ZEND_HASH_FOREACH_STR_KEY_VAL(Z_ARRVAL_P(fields),key,field){
            if(!key){valid=false;break;}
            for(i=0;i<count;i++)if(ZSTR_LEN(key)==strlen(names[i]) && memcmp(ZSTR_VAL(key),names[i],ZSTR_LEN(key))==0)break;
            if(i==count){valid=false;break;}if(i+1>last)last=i+1;
        }ZEND_HASH_FOREACH_END();
        if(!valid){art_throw("Неизвестное поле секции");return;}
        array_init(&values);
        for(i=0;i<last;i++){zval child;field=zend_hash_str_find(Z_ARRVAL_P(fields),names[i],strlen(names[i]));if(field)ZVAL_COPY(&child,field);else art_null_node(&child);add_next_index_zval(&values,&child);}
        array_init(&node);add_assoc_string(&node,"type","list");add_assoc_zval(&node,"value",&values);
        array_init(&replacement);add_assoc_string(&replacement,"name",art_wire_section_name(id));add_assoc_zval(&replacement,"value",&node);
        valid=art_message_replace(o,id,&replacement);zval_ptr_dtor(&replacement);
        if(!valid){if(!EG(exception))art_throw("Некорректные типы полей секции");return;}RETURN_ZVAL(ZEND_THIS,1,0);
    }
    ZEND_PARSE_PARAMETERS_NONE();
    if(!art_message_sections(o,&sections)){zval_ptr_dtor(&sections);return;}
    ZEND_HASH_FOREACH_VAL(Z_ARRVAL(sections),row){zval *name=art_typed_member(row,"name");if(art_section_number(Z_STR_P(name))==id){list=art_typed_member(art_typed_member(row,"value"),"value");break;}}ZEND_HASH_FOREACH_END();
    array_init(return_value);
    for(i=0;i<count;i++) {
        zval status,*value=list?zend_hash_index_find(Z_ARRVAL_P(list),(zend_ulong)i):NULL,def;
        array_init(&status);add_assoc_string(&status,"status",value?(art_typed_is(value,"null")?"null":"present"):"absent");
        if(value){zval copy;ZVAL_COPY(&copy,value);add_assoc_zval(&status,"value",&copy);}else add_assoc_null(&status,"value");
        if(id==0x70 && i!=2){array_init(&def);add_assoc_string(&def,"type",i==1?"ubyte":i==4?"uint":"bool");if(i==1 || i==4)add_assoc_string(&def,"value",i==1?"4":"0");else add_assoc_bool(&def,"value",false);add_assoc_zval(&status,"default",&def);}else add_assoc_null(&status,"default");
        add_assoc_zval(return_value,names[i],&status);
    }
    zval_ptr_dtor(&sections);
}
/** Возвращает все пять полей header с присутствием, явным null и нормативным default. */
PHP_METHOD(Artemis_Message,getHeaderFields){art_message_fields(INTERNAL_FUNCTION_PARAM_PASSTHRU,0x70,false);}
/** Заменяет header именованными типизированными полями; пропуски перед последним полем кодируются null. */
PHP_METHOD(Artemis_Message,setHeaderFields){art_message_fields(INTERNAL_FUNCTION_PARAM_PASSTHRU,0x70,true);}
/** Возвращает все тринадцать полей properties с точными типами и присутствием. */
PHP_METHOD(Artemis_Message,getPropertyFields){art_message_fields(INTERNAL_FUNCTION_PARAM_PASSTHRU,0x73,false);}
/** Заменяет properties именованными типизированными полями. */
PHP_METHOD(Artemis_Message,setPropertyFields){art_message_fields(INTERNAL_FUNCTION_PARAM_PASSTHRU,0x73,true);}
/** Возвращает неизменяемые исходные байты сетевого сообщения либо null для локального объекта. */
PHP_METHOD(Artemis_Message,getReceivedEncoded){ZEND_PARSE_PARAMETERS_NONE();if(ART_OBJ(ZEND_THIS)->received_wire)RETURN_STR_COPY(ART_OBJ(ZEND_THIS)->received_wire);RETURN_NULL();}
/** Возвращает снимок байтов последней подготовки этого объекта к отправке либо null. */
PHP_METHOD(Artemis_Message,getPreparedEncoded){ZEND_PARSE_PARAMETERS_NONE();if(ART_OBJ(ZEND_THIS)->prepared_wire)RETURN_STR_COPY(ART_OBJ(ZEND_THIS)->prepared_wire);RETURN_NULL();}
