#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "resource_format.h"
int main(int argc, char **argv) {
    assert(argc > 1);
    for (int i = 1; i < argc; ++i) {
        FILE *f = fopen(argv[i], "rb"); assert(f);
        fseek(f, 0, SEEK_END); long length = ftell(f); rewind(f);
        assert(length >= RES_HEADER_SIZE);
        unsigned char *bytes = malloc((size_t)length); assert(bytes);
        assert(fread(bytes, 1, (size_t)length, f) == (size_t)length); fclose(f);
        uint16_t slot = (uint16_t)(bytes[8] | (bytes[9] << 8));
        res_header_t h; resource_slot_t meta; char path[40];
        assert(resource_slot_resolve(slot, &meta, path, sizeof(path)));
        assert(resource_header_parse(bytes, slot, &h) == ESP_OK);
        assert(resource_payload_check(&h, &meta, (uint32_t)length) == ESP_OK);
        assert(RES_CRC32_FINAL(res_crc32_update(RES_CRC32_INIT, bytes + 128, (size_t)length - 128)) == h.crc32);
        if (h.file_type == RES_TYPE_WAV) assert(memcmp(bytes + 128, "RIFF", 4) == 0);
        free(bytes);
    }
    printf("C firmware accepted %d Android resource packages\n", argc - 1);
    return 0;
}
