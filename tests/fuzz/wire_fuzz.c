#include "artemis_wire.h"
#include <proton/message.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "../peer/sections.h"

/* Фиксированное зерно делает мутационный прогон воспроизводимым под sanitizers. */
static uint32_t next_random(uint32_t *state)
{
    *state ^= *state << 13;
    *state ^= *state >> 17;
    *state ^= *state << 5;
    return *state;
}

int main(void)
{
    char seeds[3][4096];size_t sizes[3];unsigned which;
    uint32_t state = 0x41525445u;
    unsigned iteration, accepted = 0;
    for(which=0;which<3;which++)if(!section_test_fixture(seeds[which],sizeof(seeds[which]),&sizes[which],which==0?"data":which==1?"sequence":"value",false) ||
        !art_wire_validate(seeds[which],sizes[which],4096,16))return 1;
    if (
        art_wire_validate("\xd0\xff\xff\xff\xff", 5, 4096, 16) ||
        art_wire_validate("\xc1\x02\x01\x40", 4, 4096, 16) ||
        art_utf8_validate("\xc0\x80", 2) || !art_utf8_validate("\xf0\x9f\x98\x80", 4)) return 1;
    for (iteration = 0; iteration < 100000; iteration++) {
        char input[8192], output[16384];
        size_t length, mutations, i;
        pn_message_t *message;
        which=next_random(&state)%3;length=sizes[which];memcpy(input,seeds[which],length);
        mutations = next_random(&state) % 8;
        for (i = 0; i < mutations; i++) input[next_random(&state) % length] = (char) next_random(&state);
        if ((iteration & 3u) == 0) length = next_random(&state) % sizeof(input);
        for (i = sizes[which]; i < length; i++) input[i] = (char) next_random(&state);
        if (!art_wire_validate(input, length, 4096, 16)) continue;
        accepted++;
        if (!length) continue;
        message = pn_message();
        if (!message) return 2;
        if (pn_message_decode(message, input, length) == 0) {
            size_t capacity = sizeof(output);
            (void) pn_message_encode(message, output, &capacity);
        }
        pn_message_free(message);
    }
    printf("iterations=100000 validated=%u\n", accepted);
    return accepted > 0 ? 0 : 1;
}
