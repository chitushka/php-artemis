#include "artemis_core.h"
#include "Zend/zend_smart_str.h"

static const char *const art_header_names[] = {"durable","priority","ttl","first-acquirer","delivery-count"};
static const char *const art_property_names[] = {"message-id","user-id","to","subject","reply-to","correlation-id",
    "content-type","content-encoding","absolute-expiry-time","creation-time","group-id","group-sequence","reply-to-group-id"};

zval *art_typed_member(zval *node, const char *name)
{
    if (!node) return NULL;
    ZVAL_DEREF(node);
    if (Z_TYPE_P(node)==IS_ARRAY) { zval *value=zend_hash_str_find(Z_ARRVAL_P(node),name,strlen(name));if(value)ZVAL_DEREF(value);return value; }return NULL;
}
bool art_typed_is(zval *node, const char *type)
{
    zval *name = art_typed_member(node,"type");
    return name && Z_TYPE_P(name) == IS_STRING && Z_STRLEN_P(name) == strlen(type) && memcmp(Z_STRVAL_P(name), type, strlen(type)) == 0;
}
static bool art_section_check(zval *node,unsigned id)
{
    static const char *const header_types[]={"bool","ubyte","uint","bool","uint"};
    static const char *const property_types[]={"id","binary","string","string","string","id","symbol","symbol","timestamp","timestamp","string","uint","string"};
    zval *value=art_typed_member(node,"value"), *item; size_t index=0;
    if(id==0x77)return true;
    if(id==0x75)return art_typed_is(node,"binary");
    if(id==0x70 || id==0x73 || id==0x76) {
        if(!art_typed_is(node,"list") || !value || Z_TYPE_P(value)!=IS_ARRAY)return false;
        if(id==0x76)return true;
        if(zend_hash_num_elements(Z_ARRVAL_P(value))>(id==0x70?5u:13u))return false;
        ZEND_HASH_FOREACH_VAL(Z_ARRVAL_P(value),item) {
            const char *expected=id==0x70?header_types[index]:property_types[index];index++;
            if(art_typed_is(item,"null"))continue;
            if(strcmp(expected,"id")==0){if(!art_typed_is(item,"ulong") && !art_typed_is(item,"uuid") && !art_typed_is(item,"binary") && !art_typed_is(item,"string"))return false;}
            else if(!art_typed_is(item,expected))return false;
        } ZEND_HASH_FOREACH_END();
        return true;
    }
    if(!art_typed_is(node,"map") || !value || Z_TYPE_P(value)!=IS_ARRAY)return false;
    ZEND_HASH_FOREACH_VAL(Z_ARRVAL_P(value),item) {
        ZVAL_DEREF(item);
        zval *key=zend_hash_index_find(Z_ARRVAL_P(item),0), *child=zend_hash_index_find(Z_ARRVAL_P(item),1);
        if(id==0x74){
            if(!art_typed_is(key,"string") || art_typed_is(child,"map") || art_typed_is(child,"list") || art_typed_is(child,"array") || art_typed_is(child,"described"))return false;
        } else if(!art_typed_is(key,"symbol") && !art_typed_is(key,"ulong"))return false;
    } ZEND_HASH_FOREACH_END();
    return true;
}

/* Исходные границы секций определяются до Proton; дерево не проходит через pn_message. */
bool art_sections_decode(const char *bytes,size_t length,zval *output)
{
    art_wire_section *spans=ecalloc(4096,sizeof(*spans)); size_t count=0,i,budget[2]={4096,ART_MAX_MESSAGE};
    bool valid=art_wire_split(bytes,length,4096,16,spans,4096,&count);
    array_init(output);
    for(i=0;valid && i<count;i++) {
        zval row,node; zend_string *checked=NULL;
        size_t size=spans[i].end-spans[i].value;
        ZVAL_UNDEF(&node);
        valid=art_value_decode(bytes+spans[i].value,size,&node);
        if(valid)checked=art_value_encode(&node,budget);
        valid=valid && checked && art_section_check(&node,spans[i].id);
        if(checked)zend_string_release(checked);
        if(!valid){if(!Z_ISUNDEF(node))zval_ptr_dtor(&node);break;}
        array_init(&row);add_assoc_string(&row,"name",art_wire_section_name(spans[i].id));add_assoc_zval(&row,"value",&node);
        add_assoc_stringl(&row,"encoded",bytes+spans[i].start,spans[i].end-spans[i].start);add_next_index_zval(output,&row);
    }
    efree(spans); return valid;
}
zend_string *art_sections_encode(zval *sections)
{
    smart_str bytes={0}; zval *row; size_t budget[2]={4096,ART_MAX_MESSAGE};
    if(Z_TYPE_P(sections)!=IS_ARRAY || zend_hash_num_elements(Z_ARRVAL_P(sections))>1365)return NULL;
    ZEND_HASH_FOREACH_VAL(Z_ARRVAL_P(sections),row) {
        zval *name=art_typed_member(row,"name"),*value=art_typed_member(row,"value");unsigned id;zend_string *encoded;
        if(!name || Z_TYPE_P(name)!=IS_STRING || !value)goto invalid;
        for(id=0x70;id<=0x78;id++)if(Z_STRLEN_P(name)==strlen(art_wire_section_name(id)) && memcmp(Z_STRVAL_P(name),art_wire_section_name(id),Z_STRLEN_P(name))==0)break;
        if(id>0x78 || budget[0]<2)goto invalid;
        budget[0]-=2;
        encoded=art_value_encode(value,budget);
        if(!encoded || !art_section_check(value,id)){if(encoded)zend_string_release(encoded);goto invalid;}
        if(!encoded)goto invalid;
        if((bytes.s?ZSTR_LEN(bytes.s):0)>ART_MAX_MESSAGE-3 || ZSTR_LEN(encoded)>ART_MAX_MESSAGE-3-(bytes.s?ZSTR_LEN(bytes.s):0)){zend_string_release(encoded);goto invalid;}
        smart_str_appendc(&bytes,0);smart_str_appendc(&bytes,0x53);smart_str_appendc(&bytes,(char)id);smart_str_append(&bytes,encoded);zend_string_release(encoded);
    } ZEND_HASH_FOREACH_END();
    smart_str_0(&bytes);
    if(!bytes.s)bytes.s=zend_string_init("",0,0);
    if(!art_wire_validate(ZSTR_VAL(bytes.s),ZSTR_LEN(bytes.s),4096,16))goto invalid;
    return bytes.s;
invalid:
    smart_str_free(&bytes);return NULL;
}

const char *const *art_message_field_names(unsigned id,size_t *count)
{
    *count=id==0x70?5:13;return id==0x70?art_header_names:art_property_names;
}
