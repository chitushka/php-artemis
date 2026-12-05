<?php
if (isset($argv[1], $argv[2]) && $argv[1] === 'compare') {
    $expected = unserialize(file_get_contents($argv[2]), ['allowed_classes' => false]);
    $actual = unserialize(file_get_contents($argv[3]), ['allowed_classes' => false]);
    if (PHP_VERSION_ID < 80000) {
        foreach ($expected as &$methods) foreach ($methods as &$method) foreach ($method['parameters'] as &$parameter) unset($parameter['default']);
        unset($methods, $method, $parameter);
        foreach ($actual as &$methods) foreach ($methods as &$method) foreach ($method['parameters'] as &$parameter) unset($parameter['default']);
        unset($methods, $method, $parameter);
    }
    if ($expected !== $actual) {
        fwrite(STDERR, "Stub/native API mismatch\n" . var_export(['stub' => $expected, 'native' => $actual], true));
        exit(1);
    }
    echo "Stub/native API matched\n";
    exit;
}
if (!extension_loaded('artemis')) require dirname(__DIR__) . '/artemis.stub.php';
$classes = ['Connection', 'Session', 'Sender', 'Receiver', 'Message', 'Delivery', 'ConnectionOptions', 'AmqpValue', 'Transaction', 'Operation', 'Management'];
$result = [];
foreach ($classes as $name) {
    $class = new ReflectionClass('Artemis\\' . $name);
    $methods = [];
    foreach ($class->getMethods() as $method) {
        if ($method->getDeclaringClass()->getName() !== $class->getName()) continue;
        $parameters = [];
        foreach ($method->getParameters() as $parameter) {
            $item = ['name' => $parameter->getName(), 'type' => (string) $parameter->getType(), 'optional' => $parameter->isOptional()];
            if ($parameter->isDefaultValueAvailable()) $item['default'] = $parameter->getDefaultValue();
            $parameters[] = $item;
        }
        $methods[$method->getName()] = ['visibility' => $method->isPrivate() ? 'private' : 'public',
            'static' => $method->isStatic(), 'required' => $method->getNumberOfRequiredParameters(),
            'return' => (string) $method->getReturnType(), 'parameters' => $parameters];
    }
    ksort($methods); $result[$name] = $methods;
}
echo serialize($result);
