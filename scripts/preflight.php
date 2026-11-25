<?php
if (!getenv('ARTEMIS_HOST')) {
    if (getenv('ARTEMIS_TEST_OFFLINE') === '1') exit;
    fwrite(STDERR, "ARTEMIS_HOST is required for the full suite\n"); exit(2);
}
for ($attempt = 0; $attempt < 15; $attempt++) {
    try {
        $c = new Artemis\Connection(1000, new Artemis\ConnectionOptions(['allowInsecureAuth' => true]));
        $c->open(getenv('ARTEMIS_HOST'), (int) (getenv('ARTEMIS_PORT') ?: 5672),
            getenv('ARTEMIS_USER') ?: 'artemis', getenv('ARTEMIS_PASSWORD') ?: 'artemis');
        $c->close(); exit;
    } catch (Artemis\Exception $e) {
        if ($attempt === 14) {
            fwrite(STDERR, 'AMQP preflight failed: ' . get_class($e) . ' phase=' . $e->phase . ' condition=' . $e->conditionName . "\n");
            exit(2);
        }
        usleep(200000);
    }
}
