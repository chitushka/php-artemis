#ifndef ARTEMIS_TEST_SECTIONS_H
#define ARTEMIS_TEST_SECTIONS_H

/* Независимый клиент строит секции непосредственно C API Proton, без кодека расширения. */
#define P(expr) if ((expr)!=0) goto invalid
#define E if (!pn_data_enter(data)) goto invalid
#define X if (!pn_data_exit(data)) goto invalid
static bool section_test_copy_bits(void *target,size_t target_size,const void *source,size_t source_size)
{
    if(target_size!=source_size)return false;
    memcpy(target,source,source_size);return true;
}
static bool section_test_values(pn_data_t *data)
{
    pn_uuid_t uuid;pn_decimal128_t decimal;uint32_t float_bits=0x7f800001u;uint64_t double_bits=UINT64_C(0x7ff0000000000001);float f;double d;unsigned i;
    memset(&uuid,0,sizeof(uuid));memset(&decimal,0xa5,sizeof(decimal));for(i=0;i<16;i++)uuid.bytes[i]=(char)i;
    if(!section_test_copy_bits(&f,sizeof(f),&float_bits,sizeof(float_bits)) || !section_test_copy_bits(&d,sizeof(d),&double_bits,sizeof(double_bits)))return false;
    P(pn_data_put_null(data));P(pn_data_put_bool(data,true));P(pn_data_put_bool(data,false));
    P(pn_data_put_ubyte(data,UINT8_MAX));P(pn_data_put_byte(data,INT8_MIN));P(pn_data_put_ushort(data,UINT16_MAX));P(pn_data_put_short(data,INT16_MIN));
    P(pn_data_put_uint(data,UINT32_MAX));P(pn_data_put_int(data,INT32_MIN));P(pn_data_put_ulong(data,UINT64_MAX));P(pn_data_put_long(data,INT64_MIN));
    P(pn_data_put_timestamp(data,INT64_MIN));P(pn_data_put_char(data,0x10ffff));P(pn_data_put_float(data,f));P(pn_data_put_double(data,d));
    P(pn_data_put_decimal32(data,0xdeadbeefu));P(pn_data_put_decimal64(data,UINT64_C(0xfedcba9876543210)));P(pn_data_put_decimal128(data,decimal));P(pn_data_put_uuid(data,uuid));
    P(pn_data_put_binary(data,pn_bytes(2,"\0\xff")));P(pn_data_put_string(data,pn_bytes(4,"s\0x!")));P(pn_data_put_symbol(data,pn_bytes(4,"sym!")));
    P(pn_data_put_list(data));P(pn_data_put_map(data));
    P(pn_data_put_described(data));E;P(pn_data_put_symbol(data,pn_bytes(9,"test:type")));P(pn_data_put_ulong(data,UINT64_MAX));X;
    P(pn_data_put_array(data,false,PN_UINT));E;P(pn_data_put_uint(data,0));P(pn_data_put_uint(data,UINT32_MAX));X;
    P(pn_data_put_array(data,true,PN_LIST));E;P(pn_data_put_ulong(data,999));P(pn_data_put_list(data));P(pn_data_put_list(data));E;P(pn_data_put_int(data,-1));X;X;
    P(pn_data_put_map(data));E;
    P(pn_data_put_string(data,pn_bytes(1,"1")));P(pn_data_put_string(data,pn_bytes(6,"string")));
    P(pn_data_put_symbol(data,pn_bytes(1,"1")));P(pn_data_put_string(data,pn_bytes(6,"symbol")));
    P(pn_data_put_ulong(data,1));P(pn_data_put_string(data,pn_bytes(5,"ulong")));X;
    return true;
invalid:return false;
}
static bool section_test_flush(pn_data_t *data,char *bytes,size_t capacity,size_t *used)
{
    ssize_t size=pn_data_encode(data,bytes+*used,capacity-*used);
    if(size<0 || (size_t)size>capacity-*used)return false;
    *used+=(size_t)size;pn_data_clear(data);return true;
}
static bool section_test_fixture(char *bytes,size_t capacity,size_t *length,const char *form,bool portable)
{
    pn_data_t *data=pn_data(0);pn_uuid_t uuid;unsigned i;size_t used=0;uint64_t code;
    if(!data)return false;
    memset(&uuid,0,sizeof(uuid));for(i=0;i<16;i++)uuid.bytes[i]=(char)i;
    for(code=0x70;code<=0x78;code++) {
        if(code==0x75 || code==0x76 || code==0x77) {
            uint64_t wanted=strcmp(form,"data")==0?0x75:strcmp(form,"sequence")==0?0x76:0x77;
            if(code!=wanted)continue;
        }
        P(pn_data_put_described(data));E;P(pn_data_put_ulong(data,code));
        if(code==0x70) {
            P(pn_data_put_list(data));E;P(pn_data_put_bool(data,false));P(pn_data_put_ubyte(data,4));P(pn_data_put_uint(data,600000));P(pn_data_put_bool(data,true));P(pn_data_put_uint(data,0));X;
        }else if(code==0x73){
            P(pn_data_put_list(data));E;P(pn_data_put_ulong(data,UINT64_MAX));
            if(portable){P(pn_data_put_null(data));}else{P(pn_data_put_binary(data,pn_bytes(4,"id\0x")));}
            P(pn_data_put_string(data,pn_bytes(2,"to")));P(pn_data_put_string(data,pn_bytes(7,"subject")));P(pn_data_put_string(data,pn_bytes(5,"reply")));P(pn_data_put_uuid(data,uuid));
            P(pn_data_put_symbol(data,pn_bytes(10,"text/plain")));P(pn_data_put_symbol(data,pn_bytes(4,"utf8")));
            P(pn_data_put_null(data));P(pn_data_put_timestamp(data,0));P(pn_data_put_string(data,pn_bytes(5,"group")));P(pn_data_put_uint(data,UINT32_MAX));P(pn_data_put_string(data,pn_bytes(2,"rg")));X;
        }else if(code==0x75){P(pn_data_put_binary(data,pn_bytes(3,"a\0\xff")));}
        else if(code==0x76 || code==0x77){P(pn_data_put_list(data));E;if(!section_test_values(data))goto invalid;X;}
        else {
            P(pn_data_put_map(data));E;
            if(code==0x74){P(pn_data_put_string(data,pn_bytes(4,"name")));P(pn_data_put_string(data,pn_bytes(8,"proton-c")));}
            else{P(pn_data_put_symbol(data,pn_bytes(6,"x-test")));P(pn_data_put_binary(data,pn_bytes(2,"\0\xff")));}
            X;
        }
        X;if(!section_test_flush(data,bytes,capacity,&used))goto invalid;
        if(code==0x75 || code==0x76){
            P(pn_data_put_described(data));E;P(pn_data_put_ulong(data,code));
            if(code==0x75){P(pn_data_put_binary(data,pn_bytes(0,"")));}else{P(pn_data_put_list(data));}
            X;if(!section_test_flush(data,bytes,capacity,&used))goto invalid;
        }
    }
    pn_data_free(data);*length=used;return true;
invalid:pn_data_free(data);return false;
}
#undef P
#undef E
#undef X
#endif
