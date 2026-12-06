<?php
require_once __DIR__.'/bootstrap.inc';
function av(string $type,$value): array { return ['type'=>$type,'value'=>$value]; }
function section(string $name,array $value): array { return ['name'=>$name,'value'=>$value]; }
function sectionValues(array $sections): array { return array_map(function($row){return ['name'=>$row['name'],'value'=>$row['value']];},$sections); }
function amqpValues(): array {
    $result=[av('null',null),av('bool',true),av('bool',false),av('ubyte','255'),av('byte','-128'),av('ushort','65535'),av('short','-32768'),
        av('uint','4294967295'),av('int','-2147483648'),av('ulong','18446744073709551615'),av('long','-9223372036854775808'),
        av('timestamp','-9223372036854775808'),av('char','1114111'),av('float','80000000'),av('float','7f800001'),av('double','7ff0000000000001'),
        av('double','fff0000000000000'),av('decimal32','deadbeef'),av('decimal64','fedcba9876543210'),av('decimal128',str_repeat("\xa5",16)),
        av('uuid',hex2bin('00112233445566778899aabbccddeeff')),av('binary',"\0\xff"),av('string',"текст\0🚀"),av('symbol',"sym\0bol"),
        av('list',[]),av('map',[]),av('described',[av('symbol','custom:scalar'),av('ulong','18446744073709551615')]),
        ['type'=>'array','elementType'=>'uint','described'=>false,'value'=>[av('uint','0'),av('uint','4294967295')]],
        ['type'=>'array','elementType'=>'list','described'=>true,'descriptor'=>av('ulong','999'),'value'=>[av('list',[]),av('list',[av('int','-1')])]]];
    $result[]=av('map',[[av('string','1'),av('int','1')],[av('symbol','1'),av('int','2')],[av('uint','1'),av('int','3')],[av('ulong','1'),av('int','4')],
        [av('binary',"\0"),av('string','binary-key')],[av('list',[av('bool',false)]),av('string','list-key')],[av('null',null),av('string','null-key')]]);
    return $result;
}
function messageSections(string $body='data'): array {
    $sections=[section('header',av('list',[av('bool',false),av('ubyte','0'),av('uint','4294967295'),av('bool',true),av('uint','0')])),
        section('delivery-annotations',av('map',[[av('ulong','123'),av('binary',"\0\xff")]])),
        section('message-annotations',av('map',[[av('symbol','0'),av('ulong','18446744073709551615')],[av('ulong','0'),av('timestamp','0')]])),
        section('properties',av('list',[av('ulong','18446744073709551615'),av('binary',"\0user"),av('string',"to\0"),av('string',"subject\0"),av('string',''),
            av('uuid',hex2bin('00112233445566778899aabbccddeeff')),av('symbol','application/octet-stream'),av('symbol','gzip'),av('timestamp','9223372036854775807'),
            av('timestamp','-9223372036854775808'),av('string',"group\0"),av('uint','4294967295'),av('string','reply-group')])),
        section('application-properties',av('map',[[av('string',''),av('null',null)],[av('string','n'),av('decimal32','12345678')],[av('string',"key\0"),av('char','0')]]))];
    if($body==='data') { $sections[]=section('data',av('binary',"a\0\xff"));$sections[]=section('data',av('binary','')); }
    elseif($body==='sequence') { $sections[]=section('amqp-sequence',av('list',amqpValues()));$sections[]=section('amqp-sequence',av('list',[])); }
    elseif($body==='value') $sections[]=section('amqp-value',av('list',amqpValues()));
    elseif($body!=='none') throw new RuntimeException('Неверная фикстура');
    $sections[]=section('footer',av('map',[[av('symbol','checksum'),av('binary',"\x00\x01")]]));
    return $sections;
}
