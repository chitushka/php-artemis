--TEST--
Воспроизводимые мутации полного сообщения безопасны для типизированного декодера
--INI--
memory_limit=128M
--FILE--
<?php
require __DIR__.'/message.inc';
$seeds=[];foreach(['data','sequence','value'] as $form)$seeds[]=(new Artemis\Message())->setSections(messageSections($form))->toEncoded();
mt_srand(12006);$accepted=0;
for($i=0;$i<1000;$i++){
    $bytes=$seeds[$i%3];for($n=mt_rand(0,5);$n>0;$n--)$bytes[mt_rand(0,strlen($bytes)-1)]=chr(mt_rand(0,255));
    if($i%4===0)$bytes=substr($bytes,0,mt_rand(0,strlen($bytes)));
    try{
        $message=Artemis\Message::fromEncoded($bytes);check($message->toEncoded()===$bytes);$sections=$message->getSections();
        $copy=(new Artemis\Message())->setSections($sections);check(sectionValues($copy->getSections())===sectionValues($sections));$accepted++;
    }catch(Artemis\Exception $e){}
}
check($accepted>0);echo "mutation codec OK\n";
?>
--EXPECT--
mutation codec OK
