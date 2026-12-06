#include "artemis_core.h"
#include "Zend/zend_smart_str.h"

typedef struct { const char *name; unsigned code; } art_value_type;
static const art_value_type art_value_types[]={
    {"null",0x40},{"bool",0x56},{"ubyte",0x50},{"byte",0x51},{"ushort",0x60},{"short",0x61},{"uint",0x70},{"int",0x71},
    {"ulong",0x80},{"long",0x81},{"float",0x72},{"double",0x82},{"decimal32",0x74},{"decimal64",0x84},{"decimal128",0x94},
    {"char",0x73},{"timestamp",0x83},{"uuid",0x98},{"binary",0xb0},{"string",0xb1},{"symbol",0xb3},
    {"list",0xd0},{"map",0xd1},{"array",0xf0},{"described",0x00}
};
static unsigned art_value_code(zval *name)
{
    size_t i;if(!name || Z_TYPE_P(name)!=IS_STRING)return 0xff;
    for(i=0;i<sizeof(art_value_types)/sizeof(*art_value_types);i++)if(Z_STRLEN_P(name)==strlen(art_value_types[i].name) && memcmp(Z_STRVAL_P(name),art_value_types[i].name,Z_STRLEN_P(name))==0)return art_value_types[i].code;
    return 0xff;
}
static const char *art_value_name(unsigned code)
{
    size_t i;
    if(code==0x41 || code==0x42)code=0x56;else if(code==0x43 || code==0x52)code=0x70;else if(code==0x44 || code==0x53)code=0x80;
    else if(code==0x54)code=0x71;else if(code==0x55)code=0x81;else if(code==0x45 || code==0xc0)code=0xd0;
    else if(code==0xc1)code=0xd1;else if(code==0xe0)code=0xf0;else if(code==0xa0)code=0xb0;else if(code==0xa1)code=0xb1;else if(code==0xa3)code=0xb3;
    for(i=0;i<sizeof(art_value_types)/sizeof(*art_value_types);i++)if(art_value_types[i].code==code)return art_value_types[i].name;
    return NULL;
}
static bool art_value_unsigned(zval *value,uint64_t limit,uint64_t *number,bool negative)
{
    size_t i=negative?1:0;*number=0;
    if(Z_TYPE_P(value)!=IS_STRING || Z_STRLEN_P(value)<=i || Z_STRLEN_P(value)>21 || (negative && Z_STRVAL_P(value)[0]!='-'))return false;
    for(;i<Z_STRLEN_P(value);i++){
        unsigned digit=(unsigned char)Z_STRVAL_P(value)[i]-(unsigned)'0';
        if(digit>9 || digit>limit || *number>(limit-digit)/10)return false;
        *number=*number*10+digit;
    }return true;
}
static bool art_value_signed(zval *value,int64_t minimum,int64_t maximum,uint64_t *bits)
{
    uint64_t magnitude;bool negative=Z_TYPE_P(value)==IS_STRING && Z_STRLEN_P(value) && Z_STRVAL_P(value)[0]=='-';
    uint64_t limit=negative?(uint64_t)(-(minimum+1))+1:(uint64_t)maximum;
    if(!art_value_unsigned(value,limit,&magnitude,negative))return false;
    *bits=negative?UINT64_C(0)-magnitude:magnitude;return true;
}
static bool art_value_bits(zval *value,unsigned digits,uint64_t *number)
{
    unsigned i;*number=0;if(Z_TYPE_P(value)!=IS_STRING || Z_STRLEN_P(value)!=digits)return false;
    for(i=0;i<digits;i++){int digit=art_hex((unsigned char)Z_STRVAL_P(value)[i]);if(digit<0)return false;*number=(*number<<4)|(unsigned)digit;}return true;
}
static bool art_value_append(smart_str *out,const char *bytes,size_t size)
{
    size_t used=out->s?ZSTR_LEN(out->s):0;
    if(size>ART_MAX_MESSAGE-used)return false;
    if(size)smart_str_appendl(out,bytes,size);
    return true;
}
static bool art_value_number(smart_str *out,uint64_t number,unsigned width)
{
    char bytes[8];unsigned i;
    for(i=0;i<width;i++)bytes[i]=(char)((number>>((width-i-1)*8))&255u);
    return art_value_append(out,bytes,width);
}
static void art_value_patch(smart_str *out,size_t offset,uint32_t number)
{
    unsigned i;for(i=0;i<4;i++)ZSTR_VAL(out->s)[offset+i]=(char)((number>>((3-i)*8))&255u);
}

/* Общий конструктор массива хранится отдельно от значений, включая цепочки described-конструкторов. */
static bool art_value_write(zval *node,smart_str *out,unsigned depth,size_t budget[2],bool constructor)
{
    unsigned code=art_value_code(art_typed_member(node,"type")),width=0;zval *value=art_typed_member(node,"value");uint64_t number=0;
    if(depth>16 || !budget[0] || !value || code==0xff)return false;
    budget[0]--;
    if(constructor && !art_value_number(out,code,1))return false;
    if(code==0){
        zval *descriptor,*child;
        if(Z_TYPE_P(value)!=IS_ARRAY || zend_hash_num_elements(Z_ARRVAL_P(value))!=2 || !(descriptor=zend_hash_index_find(Z_ARRVAL_P(value),0)) || !(child=zend_hash_index_find(Z_ARRVAL_P(value),1)))return false;
        if(!art_typed_is(descriptor,"ulong") && !art_typed_is(descriptor,"symbol"))return false;
        return art_value_write(descriptor,out,depth+1,budget,true) && art_value_write(child,out,depth+1,budget,true);
    }
    if(code==0xd0 || code==0xd1 || code==0xf0){
        zval *child;size_t start=out->s?ZSTR_LEN(out->s):0;uint32_t count=0;HashTable keys;bool map=code==0xd1;
        unsigned element=0xff,descriptor_count=0;
        if(Z_TYPE_P(value)!=IS_ARRAY || !art_value_number(out,0,8))return false;
        if(map)zend_hash_init(&keys,8,NULL,NULL,0);
        if(code==0xf0){
            zval *described=art_typed_member(node,"described"),*descriptors=art_typed_member(node,"descriptors"),*descriptor=art_typed_member(node,"descriptor");
            element=art_value_code(art_typed_member(node,"elementType"));
            if(element==0xff || element==0x40 || element==0 || (described && Z_TYPE_P(described)!=IS_TRUE && Z_TYPE_P(described)!=IS_FALSE))goto invalid;
            if(described && zend_is_true(described)){
                if(descriptors){
                    if(descriptor || Z_TYPE_P(descriptors)!=IS_ARRAY || !zend_hash_num_elements(Z_ARRVAL_P(descriptors)))goto invalid;
                    ZEND_HASH_FOREACH_VAL(Z_ARRVAL_P(descriptors),descriptor){
                        if(++descriptor_count>16 || depth+descriptor_count>16 || (!art_typed_is(descriptor,"ulong") && !art_typed_is(descriptor,"symbol")) ||
                            !art_value_number(out,0,1) || !art_value_write(descriptor,out,depth+descriptor_count,budget,true))goto invalid;
                    }ZEND_HASH_FOREACH_END();
                }else{
                    descriptor_count=1;
                    if((!art_typed_is(descriptor,"ulong") && !art_typed_is(descriptor,"symbol")) || !art_value_number(out,0,1) || !art_value_write(descriptor,out,depth+1,budget,true))goto invalid;
                }
            }else if(descriptor || descriptors)goto invalid;
            if(!art_value_number(out,element,1))goto invalid;
        }
        ZEND_HASH_FOREACH_VAL(Z_ARRVAL_P(value),child){
            if(map){
                zval *key,*item;smart_str encoded={0};
                ZVAL_DEREF(child);
                if(Z_TYPE_P(child)!=IS_ARRAY || zend_hash_num_elements(Z_ARRVAL_P(child))!=2 || !(key=zend_hash_index_find(Z_ARRVAL_P(child),0)) || !(item=zend_hash_index_find(Z_ARRVAL_P(child),1)))goto invalid;
                if(!art_value_write(key,&encoded,depth+1,budget,true)){smart_str_free(&encoded);goto invalid;}
                smart_str_0(&encoded);
                if(zend_hash_exists(&keys,encoded.s)){smart_str_free(&encoded);goto invalid;}
                {zval marker;ZVAL_TRUE(&marker);zend_hash_add(&keys,encoded.s,&marker);}
                if(!art_value_append(out,ZSTR_VAL(encoded.s),ZSTR_LEN(encoded.s))){smart_str_free(&encoded);goto invalid;}
                smart_str_free(&encoded);if(!art_value_write(item,out,depth+1,budget,true))goto invalid;
                count+=2;
            }else{
                if(code==0xf0 && art_value_code(art_typed_member(child,"type"))!=element)goto invalid;
                if(!art_value_write(child,out,depth+1+descriptor_count,budget,code!=0xf0))goto invalid;
                count++;
            }
        }ZEND_HASH_FOREACH_END();
        if(map)zend_hash_destroy(&keys);
        art_value_patch(out,start,(uint32_t)(ZSTR_LEN(out->s)-start-4));art_value_patch(out,start+4,count);return true;
invalid:
        if(map)zend_hash_destroy(&keys);
        return false;
    }
    switch(code){
        case 0x40:return Z_TYPE_P(value)==IS_NULL;
        case 0x56:if(Z_TYPE_P(value)!=IS_TRUE && Z_TYPE_P(value)!=IS_FALSE)return false;number=zend_is_true(value)?1:0;width=1;break;
        case 0x50:if(!art_value_unsigned(value,UINT8_MAX,&number,false))return false;width=1;break;
        case 0x51:if(!art_value_signed(value,INT8_MIN,INT8_MAX,&number))return false;width=1;break;
        case 0x60:if(!art_value_unsigned(value,UINT16_MAX,&number,false))return false;width=2;break;
        case 0x61:if(!art_value_signed(value,INT16_MIN,INT16_MAX,&number))return false;width=2;break;
        case 0x70:if(!art_value_unsigned(value,UINT32_MAX,&number,false))return false;width=4;break;
        case 0x71:if(!art_value_signed(value,INT32_MIN,INT32_MAX,&number))return false;width=4;break;
        case 0x73:if(!art_value_unsigned(value,0x10ffff,&number,false) || (number>=0xd800 && number<=0xdfff))return false;width=4;break;
        case 0x80:if(!art_value_unsigned(value,UINT64_MAX,&number,false))return false;width=8;break;
        case 0x81:case 0x83:if(!art_value_signed(value,INT64_MIN,INT64_MAX,&number))return false;width=8;break;
        case 0x72:case 0x74:if(!art_value_bits(value,8,&number))return false;width=4;break;
        case 0x82:case 0x84:if(!art_value_bits(value,16,&number))return false;width=8;break;
        case 0x94:case 0x98:
            if(Z_TYPE_P(value)!=IS_STRING || Z_STRLEN_P(value)!=16 || budget[1]<16)return false;
            budget[1]-=16;return art_value_append(out,Z_STRVAL_P(value),16);
        case 0xb0:case 0xb1:case 0xb3:{
            size_t i;
            if(Z_TYPE_P(value)!=IS_STRING || Z_STRLEN_P(value)>budget[1])return false;
            if(code==0xb1 && !art_utf8_validate(Z_STRVAL_P(value),Z_STRLEN_P(value)))return false;
            if(code==0xb3)for(i=0;i<Z_STRLEN_P(value);i++)if((unsigned char)Z_STRVAL_P(value)[i]>127)return false;
            budget[1]-=Z_STRLEN_P(value);
            return art_value_number(out,Z_STRLEN_P(value),4) && art_value_append(out,Z_STRVAL_P(value),Z_STRLEN_P(value));
        }
        default:return false;
    }
    return art_value_number(out,number,width);
}
zend_string *art_value_encode(zval *node,size_t budget[2])
{
    smart_str out={0};if(!art_value_write(node,&out,0,budget,true)){smart_str_free(&out);return NULL;}
    smart_str_0(&out);return out.s;
}

typedef struct {const unsigned char *p;size_t size,pos,nodes;} art_value_cursor;
static bool art_value_read_number(art_value_cursor *c,unsigned width,uint64_t *number)
{
    unsigned i;*number=0;if(width>c->size-c->pos)return false;
    for(i=0;i<width;i++)*number=(*number<<8)|c->p[c->pos++];
    return true;
}
static bool art_value_read(art_value_cursor *c,zval *output,unsigned depth,int constructor)
{
    uint64_t raw,size,count;unsigned code,width=0;const char *name;char text[40];zval value;
    array_init(output);
    if(depth>16 || c->nodes++>=4096)return false;
    if(constructor<0){if(!art_value_read_number(c,1,&raw))return false;code=(unsigned)raw;}else code=(unsigned)constructor;
    name=art_value_name(code);if(!name)return false;add_assoc_string(output,"type",name);
    if(code==0){
        zval descriptor,child;array_init(&value);
        if(!art_value_read(c,&descriptor,depth+1,-1)){zval_ptr_dtor(&descriptor);zval_ptr_dtor(&value);return false;}
        if(!art_typed_is(&descriptor,"ulong") && !art_typed_is(&descriptor,"symbol")){zval_ptr_dtor(&descriptor);zval_ptr_dtor(&value);return false;}
        add_next_index_zval(&value,&descriptor);
        if(!art_value_read(c,&child,depth+1,-1)){zval_ptr_dtor(&child);zval_ptr_dtor(&value);return false;}
        add_next_index_zval(&value,&child);add_assoc_zval(output,"value",&value);return true;
    }
    if(code==0x45){array_init(&value);add_assoc_zval(output,"value",&value);return true;}
    if(code==0xc0 || code==0xc1 || code==0xd0 || code==0xd1 || code==0xe0 || code==0xf0){
        bool map=code==0xc1 || code==0xd1,array=code==0xe0 || code==0xf0;size_t outer=c->size,end;
        unsigned bytes=code==0xc0 || code==0xc1 || code==0xe0?1:4,element=0,described=0;
        if(!art_value_read_number(c,bytes,&size) || size<bytes || size>c->size-c->pos)return false;
        end=c->pos+(size_t)size;c->size=end;
        if(!art_value_read_number(c,bytes,&count) || count>4096 || (map && count%2))return false;
        if(array){
            zval descriptors;array_init(&descriptors);
            if(!art_value_read_number(c,1,&raw)){zval_ptr_dtor(&descriptors);return false;}
            while(raw==0){
                zval descriptor;
                if(++described>16 || !art_value_read(c,&descriptor,depth+described,-1)){if(described<=16)zval_ptr_dtor(&descriptor);zval_ptr_dtor(&descriptors);return false;}
                if(!art_typed_is(&descriptor,"ulong") && !art_typed_is(&descriptor,"symbol")){zval_ptr_dtor(&descriptor);zval_ptr_dtor(&descriptors);return false;}
                add_next_index_zval(&descriptors,&descriptor);
                if(!art_value_read_number(c,1,&raw)){zval_ptr_dtor(&descriptors);return false;}
            }
            element=(unsigned)raw;name=art_value_name(element);
            if(!name || element==0x40){zval_ptr_dtor(&descriptors);return false;}
            add_assoc_string(output,"elementType",name);add_assoc_bool(output,"described",described!=0);
            if(described==1){zval copy;ZVAL_COPY(&copy,zend_hash_index_find(Z_ARRVAL(descriptors),0));add_assoc_zval(output,"descriptor",&copy);zval_ptr_dtor(&descriptors);}
            else if(described>1)add_assoc_zval(output,"descriptors",&descriptors);else zval_ptr_dtor(&descriptors);
        }
        array_init(&value);
        while(count){
            zval child;
            if(!art_value_read(c,&child,depth+1+described,array?(int)element:-1)){zval_ptr_dtor(&child);zval_ptr_dtor(&value);return false;}
            count--;
            if(map){
                zval item,pair;array_init(&pair);add_next_index_zval(&pair,&child);
                if(!art_value_read(c,&item,depth+1,-1)){zval_ptr_dtor(&item);zval_ptr_dtor(&pair);zval_ptr_dtor(&value);return false;}
                count--;add_next_index_zval(&pair,&item);add_next_index_zval(&value,&pair);
            }else add_next_index_zval(&value,&child);
        }
        if(c->pos!=end){zval_ptr_dtor(&value);return false;}c->size=outer;add_assoc_zval(output,"value",&value);return true;
    }
    switch(code){
        case 0x40:add_assoc_null(output,"value");return true;
        case 0x41:case 0x42:add_assoc_bool(output,"value",code==0x41);return true;
        case 0x43:case 0x44:add_assoc_string(output,"value","0");return true;
        case 0x56:if(!art_value_read_number(c,1,&raw) || raw>1)return false;add_assoc_bool(output,"value",raw!=0);return true;
        case 0x50:case 0x51:case 0x52:case 0x53:case 0x54:case 0x55:width=1;break;
        case 0x60:case 0x61:width=2;break;
        case 0x70:case 0x71:case 0x72:case 0x73:case 0x74:width=4;break;
        case 0x80:case 0x81:case 0x82:case 0x83:case 0x84:width=8;break;
        case 0x94:case 0x98:
            if(16>c->size-c->pos)return false;
            add_assoc_stringl(output,"value",(const char *)c->p+c->pos,16);c->pos+=16;return true;
        case 0xa0:case 0xa1:case 0xa3:case 0xb0:case 0xb1:case 0xb3:
            if(!art_value_read_number(c,code<0xb0?1:4,&size) || size>c->size-c->pos)return false;
            if((code==0xa1 || code==0xb1) && !art_utf8_validate((const char *)c->p+c->pos,(size_t)size))return false;
            if(code==0xa3 || code==0xb3){size_t i;for(i=0;i<(size_t)size;i++)if(c->p[c->pos+i]>127)return false;}
            add_assoc_stringl(output,"value",(const char *)c->p+c->pos,(size_t)size);c->pos+=(size_t)size;return true;
        default:return false;
    }
    if(!art_value_read_number(c,width,&raw))return false;
    if(code==0x73 && (raw>0x10ffff || (raw>=0xd800 && raw<=0xdfff)))return false;
    if(code==0x72 || code==0x74 || code==0x82 || code==0x84)(void)snprintf(text,sizeof(text),width==4?"%08llx":"%016llx",(unsigned long long)raw);
    else if((code==0x51 || code==0x54 || code==0x55 || code==0x61 || code==0x71 || code==0x81 || code==0x83) && (raw & (UINT64_C(1)<<(width*8-1)))){
        uint64_t magnitude=width==8?UINT64_C(0)-raw:(UINT64_C(1)<<(width*8))-raw;
        (void)snprintf(text,sizeof(text),"-%llu",(unsigned long long)magnitude);
    }else (void)snprintf(text,sizeof(text),"%llu",(unsigned long long)raw);
    add_assoc_string(output,"value",text);return true;
}
bool art_value_decode(const char *bytes,size_t size,zval *output)
{
    art_value_cursor cursor={(const unsigned char *)bytes,size,0,0};
    return art_value_read(&cursor,output,0,-1) && cursor.pos==size;
}
