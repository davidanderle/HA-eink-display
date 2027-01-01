#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdbool.h>
#include "unity.h"
#include "it8951.h"

// Expose the low-level testee functions from the driver
extern bool send_command(stIT8951_Handler_t *hdlr, const eIT8951_Command_t cmd);
extern bool write_bytes(stIT8951_Handler_t *hdlr, const uint8_t *const data, const int32_t count);
extern bool read_data(stIT8951_Handler_t *hdlr, uint16_t *const data, const int32_t count);
extern bool write_data(stIT8951_Handler_t *hdlr, const uint16_t *const data, const int32_t count);

/// @brief Used to store the current state of the nCS pin
static bool ncs = 1;
static uint8_t *_txdata;
static uint16_t *_rxdata;
static uint32_t _txcount = 0;
static uint32_t _cnt = 0;

// TODO: These tests should be rewritten with parametric testing (see Claude) 

static bool mock_spi_transcieve(const void *tx, void *rx, size_t len) {
    // This big-endian buffer is simulateing data returned by the IT8951. Note:
    // the first 4 bytes are dummy and should be ignored by the processing func
    static const uint8_t rxdata[] = {0x00,0x00,0x00,0x00,0x12,0x34,0x00,0x00,0x7F,0xFF,0x80,0x00,0xFF,0xFF};
    assert(len <= sizeof(rxdata));

    _cnt++;

    if(!_txdata) {
        printf("txdata buffer cannot be NULL\n");
        return false;
    } else {
        TEST_ASSERT_FALSE(ncs);
        memcpy(&_txdata[_txcount], tx, len);
        if(rx){
            memcpy(rx, &rxdata[_txcount], len);
        }
        _txcount += len;
        for(uint32_t i=0; i<len; i++){
            if(rx) {
                printf("tx: 0x%02x, rx: 0x%02x\n", ((uint8_t*)tx)[i], ((uint8_t*)rx)[i]);
            } else {
                printf("tx: 0x%02x\n", ((uint8_t*)tx)[i]);
            }
        }
        return true;
    }
}

static inline void mock_set_ncs(bool state) {
    ncs = state;
}

static bool hrdy = true;
static bool mock_wait_hrdy(void) {
    return hrdy;
}

static void mock_delay_ms(uint32_t ms) {
    (void)ms;
}

static stIT8951_Handler_t hdlr = {
    .spi_transcieve = mock_spi_transcieve,
    .set_ncs = mock_set_ncs,
    .vcom_mv = INT_MAX,
    .wait_hrdy = mock_wait_hrdy,
    .delay_ms = mock_delay_ms,
};

void setUp(void) {}
void tearDown(void) {}
void suiteSetUp(void) {
    printf("==[ Testing IT8951 driver... ]==\n");
}

void test_send_command(const eIT8951_Command_t cmd, uint8_t *expected_tx) {
    const size_t size = (1+1)*sizeof(uint16_t);
    _txdata = calloc(size, sizeof(*_txdata));
    _txcount = _cnt =  0;
    if(_txdata) {
        TEST_ASSERT_TRUE(ncs);
        TEST_ASSERT_TRUE(send_command(&hdlr, cmd));
        TEST_ASSERT_TRUE(ncs);
        TEST_ASSERT_EQUAL_HEX8_ARRAY(expected_tx, _txdata, size);
        TEST_ASSERT_EQUAL(size/2, _cnt);
        free(_txdata);
    } else {
        printf("TEST: Insufficient memory!\n");
    }
}
void test_send_command_multiple_args(void) {
    test_send_command(IT8951_COMMAND_SYS_RUN,      (uint8_t[]){0x60, 0x00, 0x00, 0x01});
    test_send_command(IT8951_COMMAND_STANDBY,      (uint8_t[]){0x60, 0x00, 0x00, 0x02});
    test_send_command(IT8951_COMMAND_CMD_VCOM,     (uint8_t[]){0x60, 0x00, 0x00, 0x39});
    test_send_command(IT8951_COMMAND_GET_DEV_INFO, (uint8_t[]){0x60, 0x00, 0x03, 0x02});
}

void test_write_data(const uint16_t *const data, int32_t count, uint8_t *expected_tx) {
    const size_t size = (1+count)*sizeof(uint16_t);
    _txdata = calloc(size, sizeof(*_txdata));
    _txcount = _cnt =  0;
    if(_txdata) {
        TEST_ASSERT_TRUE(ncs);
        TEST_ASSERT_TRUE(write_data(&hdlr, data, count));
        TEST_ASSERT_TRUE(ncs);
        // Nothing is sent, not even the preamble, if there's no data
        TEST_ASSERT_EQUAL(count == 0 ? 0 : size/2, _cnt);
        TEST_ASSERT_EQUAL_HEX8_ARRAY(expected_tx, _txdata, size);
        free(_txdata);
    } else {
        printf("Insufficient memory!\n");
    }
}
void test_write_data_multiple_args(void) {
    test_write_data((uint16_t[]){0x0000, 0x0203, 0x8567}, 3, 
                    (uint8_t []){0x00, 0x00, 0x00, 0x00, 0x02, 0x03, 0x85, 0x67});
    test_write_data((uint16_t[]){0x7FFF}, 1,
                    (uint8_t []){0x00, 0x00, 0x7F, 0xFF});
    test_write_data((uint16_t[]){0xFFFF}, 1,
                    (uint8_t []){0x00, 0x00, 0xFF, 0xFF});
    test_write_data((uint16_t[]){0}, 0, (uint8_t[]){0x00, 0x00});
}

void test_read_data(const int32_t count, uint8_t *expected_tx, uint16_t *expected_rx) {
    const size_t size = (2+count)*sizeof(uint16_t);
    _txdata = calloc(size, sizeof(*_txdata));
    _rxdata = calloc(count, sizeof(*_rxdata));
    _txcount = _cnt =  0;
    if(_txdata && (_rxdata || count == 0)) {
        TEST_ASSERT_TRUE(ncs);
        TEST_ASSERT_TRUE(read_data(&hdlr, _rxdata, count));
        TEST_ASSERT_TRUE(ncs);
        TEST_ASSERT_EQUAL(count == 0 ? 0 : size/2, _cnt);
        if(count != 0){
            TEST_ASSERT_EQUAL_HEX8_ARRAY(expected_tx, _txdata, size);
            TEST_ASSERT_EQUAL_HEX16_ARRAY(expected_rx, _rxdata, count);
        }
        free(_txdata);
        free(_rxdata);
    } else {
        printf("Insufficient memory!\n");
    }
}
void test_read_data_multiple_args(void) {
    test_read_data(0, NULL, NULL);
    test_read_data(1, (uint8_t[]){0x10,0x00,0x00,0x00,0x00,0x00}, 
                      (uint16_t[]){0x1234});
    test_read_data(5, (uint8_t[]){0x10,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00}, 
                      (uint16_t[]){0x1234, 0x0000, 0x7FFF, 0x8000, 0xFFFF});
}

void test_hrdy_timeout(void) {
    uint8_t buff[16];
    _txdata = buff;
    _txcount = _cnt = 0;
    hrdy = false;
    TEST_ASSERT_FALSE(send_command(&hdlr, IT8951_COMMAND_SYS_RUN));
    TEST_ASSERT_FALSE(write_data(&hdlr, (uint16_t[]){1}, 1));
    TEST_ASSERT_FALSE(read_data(&hdlr, (uint16_t[1]){0}, 1));
    TEST_ASSERT_TRUE(ncs);
    TEST_ASSERT_EQUAL(0, _cnt);
    hrdy = true;
}

static const void *background_data;
static size_t background_len;
static bool background_ok;
static bool mock_spi_write_begin(const void *tx, size_t len) {
    TEST_ASSERT_FALSE(ncs);
    background_data = tx;
    background_len = len;
    return background_ok;
}
static bool mock_spi_write_end(void) {
    // The IT8951 must stay selected until everything is sent
    TEST_ASSERT_FALSE(ncs);
    background_data = NULL;
    return true;
}

void test_background_write(void) {
    uint8_t buff[64];
    const uint8_t pixels[8] = {0};
    const stIT8951_ImageInfo_t info = {.bpp = IT8951_COLOR_DEPTH_BPP_4BIT};
    const stRectangle_t rect = {0, 0, 4, 4};
    stIT8951_Handler_t h = hdlr;
    h.panel_area = (stRectangle_t){0, 0, 16, 16};
    h.spi_write_begin = mock_spi_write_begin;
    h.spi_write_end = mock_spi_write_end;
    _txdata = buff;

    _txcount = 0;
    background_ok = true;
    TEST_ASSERT_TRUE(it8951_write_packed_pixels_begin(&h, &info, &rect, pixels, 16));
    TEST_ASSERT_FALSE(ncs);
    TEST_ASSERT_EQUAL_PTR(pixels, background_data);
    TEST_ASSERT_EQUAL(sizeof(pixels), background_len);
    TEST_ASSERT_TRUE(it8951_write_packed_pixels_end(&h));
    TEST_ASSERT_TRUE(ncs);
    TEST_ASSERT_NULL(background_data);
    // LD_IMG_END comes last
    TEST_ASSERT_EQUAL_HEX8_ARRAY(((uint8_t[]){0x60, 0x00, 0x00, 0x22}), &buff[_txcount - 4], 4);

    // The bus is released if the transfer can't start
    _txcount = 0;
    background_ok = false;
    TEST_ASSERT_FALSE(it8951_write_packed_pixels_begin(&h, &info, &rect, pixels, 16));
    TEST_ASSERT_TRUE(ncs);
}

void test_rotated_bounds(void) {
    uint8_t buff[64];
    const uint8_t pixels[8] = {0};
    // Only fits on the panel after a rotation by 90 or 270 degrees
    const stRectangle_t rect = {4, 28, 4, 4};
    stIT8951_ImageInfo_t info = {.bpp = IT8951_COLOR_DEPTH_BPP_4BIT};
    stIT8951_Handler_t h = hdlr;
    h.panel_area = (stRectangle_t){0, 0, 32, 16};
    h.spi_write_begin = mock_spi_write_begin;
    h.spi_write_end = mock_spi_write_end;
    _txdata = buff;
    background_ok = true;

    for(eIT8951_RotationMode_t r = IT8951_ROTATION_MODE_0; r <= IT8951_ROTATION_MODE_270; r++) {
        const bool fits = r == IT8951_ROTATION_MODE_90 || r == IT8951_ROTATION_MODE_270;
        info.rotation = r;
        _txcount = 0;
        TEST_ASSERT_EQUAL(fits, it8951_write_packed_pixels_begin(&h, &info, &rect, pixels, 16));
        if(fits) {
            // LD_IMG_AREA, then its arguments: the image info and the rectangle
            TEST_ASSERT_EQUAL_HEX8_ARRAY(((uint8_t[]){0x60, 0x00, 0x00, 0x21, 0x00, 0x00, 0x00, 0x20 | r, 
                                                      0, 4, 0, 28, 0, 4, 0, 4}), buff, 16);
            TEST_ASSERT_TRUE(it8951_write_packed_pixels_end(&h));
        } else {
            TEST_ASSERT_EQUAL(0, _txcount);
        }
        TEST_ASSERT_TRUE(ncs);
    }
}

void test_pack_pixels(eIT8951_ColorDepth_t bpp, stRectangle_t *rect, uint16_t *expected_out, uint32_t count){
    const uint32_t area = rectangle_get_area(rect);
    uint8_t *in_pixels = malloc(area*sizeof(*in_pixels));
    memset(in_pixels, 0x0F, area);
    // TODO: 4 is 16bit/4bpp ->4pix/word
    uint16_t *packed_pixels = malloc((rect->width/4+2)*rect->height*sizeof(uint16_t));

    if(packed_pixels && in_pixels) {
        uint32_t cnt;
        it8951_pack_pixels(&(stIT8951_ImageInfo_t){
            .endianness = IT8951_ENDIANNESS_LITTLE,
            .bpp = bpp,
            .rotation = IT8951_ROTATION_MODE_0
        }, rect, in_pixels, packed_pixels, &cnt);
        TEST_ASSERT_EQUAL_UINT32(count, cnt);
        TEST_ASSERT_EQUAL_HEX16_ARRAY(expected_out, packed_pixels, count);
        if(count == 1)
            printf("%x\n", packed_pixels[0]);
        else if(count == 2)
            printf("%x,%x\n", packed_pixels[0], packed_pixels[1]);
        else if(count == 4)
            printf("%x,%x,%x,%x\n", packed_pixels[0], packed_pixels[1],packed_pixels[2], packed_pixels[3]);
    } else {
        printf("Insufficient memory!\n");
    }
    free(in_pixels);
    free(packed_pixels);
}

void test_pack_pixels_multiple_args(void) {
    test_pack_pixels(IT8951_COLOR_DEPTH_BPP_4BIT, &(stRectangle_t){0, 0, 4, 1}, (uint16_t[]){0xFFFF}, 1),
    test_pack_pixels(IT8951_COLOR_DEPTH_BPP_4BIT, &(stRectangle_t){3, 0, 4, 1}, (uint16_t[]){0xF000, 0x0FFF}, 2);
    test_pack_pixels(IT8951_COLOR_DEPTH_BPP_4BIT, &(stRectangle_t){0, 0, 1, 4}, (uint16_t[]){0x000F,0x000F,0x000F,0x000F}, 4),
    test_pack_pixels(IT8951_COLOR_DEPTH_BPP_4BIT, &(stRectangle_t){0, 0, 2, 2}, (uint16_t[]){0x00FF, 0x00FF}, 2),
    test_pack_pixels(IT8951_COLOR_DEPTH_BPP_4BIT, &(stRectangle_t){0, 1, 2, 2}, (uint16_t[]){0x00FF, 0x00FF}, 2),
    test_pack_pixels(IT8951_COLOR_DEPTH_BPP_4BIT, &(stRectangle_t){0, 2, 2, 2}, (uint16_t[]){0x00FF, 0x00FF}, 2),
    test_pack_pixels(IT8951_COLOR_DEPTH_BPP_4BIT, &(stRectangle_t){0, 3, 2, 2}, (uint16_t[]){0x00FF, 0x00FF}, 2),
    test_pack_pixels(IT8951_COLOR_DEPTH_BPP_4BIT, &(stRectangle_t){1, 0, 2, 2}, (uint16_t[]){0x0FF0, 0x0FF0}, 2);
    test_pack_pixels(IT8951_COLOR_DEPTH_BPP_4BIT, &(stRectangle_t){1, 1, 2, 2}, (uint16_t[]){0x0FF0, 0x0FF0}, 2);
    test_pack_pixels(IT8951_COLOR_DEPTH_BPP_4BIT, &(stRectangle_t){1, 2, 2, 2}, (uint16_t[]){0x0FF0, 0x0FF0}, 2);
    test_pack_pixels(IT8951_COLOR_DEPTH_BPP_4BIT, &(stRectangle_t){1, 3, 2, 2}, (uint16_t[]){0x0FF0, 0x0FF0}, 2);
    test_pack_pixels(IT8951_COLOR_DEPTH_BPP_4BIT, &(stRectangle_t){2, 0, 2, 2}, (uint16_t[]){0xFF00, 0xFF00}, 2);
    test_pack_pixels(IT8951_COLOR_DEPTH_BPP_4BIT, &(stRectangle_t){2, 1, 2, 2}, (uint16_t[]){0xFF00, 0xFF00}, 2);
    test_pack_pixels(IT8951_COLOR_DEPTH_BPP_4BIT, &(stRectangle_t){2, 2, 2, 2}, (uint16_t[]){0xFF00, 0xFF00}, 2);
    test_pack_pixels(IT8951_COLOR_DEPTH_BPP_4BIT, &(stRectangle_t){2, 3, 2, 2}, (uint16_t[]){0xFF00, 0xFF00}, 2);
    test_pack_pixels(IT8951_COLOR_DEPTH_BPP_4BIT, &(stRectangle_t){3, 0, 2, 2}, (uint16_t[]){0xF000, 0x000F, 0xF000, 0x000F}, 4);
    test_pack_pixels(IT8951_COLOR_DEPTH_BPP_4BIT, &(stRectangle_t){3, 1, 2, 2}, (uint16_t[]){0xF000, 0x000F, 0xF000, 0x000F}, 4);
    test_pack_pixels(IT8951_COLOR_DEPTH_BPP_4BIT, &(stRectangle_t){3, 2, 2, 2}, (uint16_t[]){0xF000, 0x000F, 0xF000, 0x000F}, 4);
    test_pack_pixels(IT8951_COLOR_DEPTH_BPP_4BIT, &(stRectangle_t){3, 3, 2, 2}, (uint16_t[]){0xF000, 0x000F, 0xF000, 0x000F}, 4);
    test_pack_pixels(IT8951_COLOR_DEPTH_BPP_4BIT, &(stRectangle_t){4, 0, 2, 2}, (uint16_t[]){0x00FF, 0x00FF}, 2);
    test_pack_pixels(IT8951_COLOR_DEPTH_BPP_4BIT, &(stRectangle_t){4, 1, 2, 2}, (uint16_t[]){0x00FF, 0x00FF}, 2);
    test_pack_pixels(IT8951_COLOR_DEPTH_BPP_4BIT, &(stRectangle_t){4, 2, 2, 2}, (uint16_t[]){0x00FF, 0x00FF}, 2);
    test_pack_pixels(IT8951_COLOR_DEPTH_BPP_4BIT, &(stRectangle_t){4, 3, 2, 2}, (uint16_t[]){0x00FF, 0x00FF}, 2);
}

static void test_rectangle_union(void) {
    const stRectangle_t a = {8, 100, 40, 20}, b = {1800, 4, 72, 40}, inner = {12, 104, 8, 8};
    const stRectangle_t both = {8, 4, 1864, 116};
    stRectangle_t r = rectangle_union(&a, &b);
    TEST_ASSERT_EQUAL_MEMORY(&both, &r, sizeof(r));
    r = rectangle_union(&b, &a);
    TEST_ASSERT_EQUAL_MEMORY(&both, &r, sizeof(r));
    r = rectangle_union(&inner, &a);
    TEST_ASSERT_EQUAL_MEMORY(&a, &r, sizeof(r));
}

// A simple model of a controller that hangs. It's based on what was seen on the board, but
// it's not proof that the real one behaves like this
static struct {
    enum { SIM_IDLE, SIM_IMAGE, SIM_REPLY, SIM_DEAD } state; // What it's waiting for
    bool is_command, is_read, is_first;
    uint16_t reply[24];
    int reply_len, reply_pos;
    int skip; // Dummy word in front of a reply
    uint16_t regs[0x1300/2];
    uint16_t last_command;
    int transfers;
    bool is_image_info_due;
    bool is_loader_broken; // The next rotated image hangs it, but another one repairs it
} sim;

static void sim_command(uint16_t cmd) {
    sim.last_command = cmd;
    sim.is_image_info_due = cmd == IT8951_COMMAND_LD_IMG_AREA;
    if(cmd == IT8951_COMMAND_LD_IMG_END && sim.state == SIM_IMAGE) {
        sim.state = SIM_IDLE;
        sim.is_loader_broken = true;
    }
    if(sim.state != SIM_IDLE) return;
    if(cmd == IT8951_COMMAND_GET_DEV_INFO) {
        memset(sim.reply, 0, sizeof(sim.reply));
        sim.reply[0] = 1872;
        sim.reply[1] = 1404;
        sim.reply_len = 20;
        sim.reply_pos = 0;
    }
}
static bool sim_transcieve(const void *tx, void *rx, size_t len) {
    TEST_ASSERT_FALSE(ncs);
    if(len != 2) {
        // Only the pixels are sent at once
        TEST_ASSERT_EQUAL(IT8951_COMMAND_LD_IMG_AREA, sim.last_command);
        TEST_ASSERT_FALSE(sim.is_command || sim.is_read);
        return true;
    }
    const uint16_t word = __builtin_bswap16(*(const uint16_t*)tx);
    uint16_t out = 0;
    sim.transfers++;
    if(sim.is_first) {
        sim.is_first = false;
        sim.is_command = word == IT8951_SPI_PREAMBLE_COMMAND;
        sim.is_read = word == IT8951_SPI_PREAMBLE_READ_DATA;
        sim.skip = 1;
    } else if(sim.is_command) {
        sim_command(word);
    } else if(sim.is_read) {
        // Reading alone wasn't enough on the board
        if(sim.state == SIM_REPLY && sim.last_command == IT8951_COMMAND_GET_DEV_INFO) sim.state = SIM_IDLE;
        if(sim.skip > 0) sim.skip--;
        else if(sim.reply_pos < sim.reply_len) out = sim.reply[sim.reply_pos++];
    } else if(sim.last_command == IT8951_COMMAND_LD_IMG_AREA && sim.is_image_info_due) {
        sim.is_image_info_due = false;
        if((word & 0b11) == IT8951_ROTATION_MODE_0) sim.is_loader_broken = false;
        else if(sim.is_loader_broken) sim.state = SIM_IMAGE;
    } else if(sim.last_command == IT8951_COMMAND_REG_RD) {
        sim.reply[0] = sim.regs[word/2];
        sim.reply_len = 1;
        sim.reply_pos = 0;
    } else if(sim.last_command == IT8951_COMMAND_CMD_VCOM) {
        sim.reply[0] = 1580;
        sim.reply_len = 1;
        sim.reply_pos = 0;
    }
    if(rx) *(uint16_t*)rx = __builtin_bswap16(out);
    return true;
}
static void sim_set_ncs(bool state) {
    ncs = state;
    sim.is_first = true;
}
static bool sim_get_hrdy(void) {
    return sim.state == SIM_IDLE;
}
static uint32_t sim_ms;
static void sim_delay_ms(uint32_t ms) {
    sim_ms += ms;
}

void test_release(void) {
    stIT8951_Handler_t h = {
        .spi_transcieve = sim_transcieve, .set_ncs = sim_set_ncs, .wait_hrdy = sim_get_hrdy,
        .get_hrdy = sim_get_hrdy, .delay_ms = sim_delay_ms, .vcom_mv = INT_MAX,
    };
    for(int state = SIM_IDLE; state <= SIM_DEAD; state++) {
        memset(&sim, 0, sizeof(sim));
        sim.state = state;
        sim.regs[IT8951_REGISTER_I80CPCR/2] = 1; // It has kept its power
        sim_ms = 0;
        TEST_ASSERT_EQUAL(state != SIM_DEAD, it8951_init(&h));
        TEST_ASSERT_TRUE(ncs);
        // Only an image that can't be damaged may be kept
        if(state != SIM_DEAD) TEST_ASSERT_EQUAL(state == SIM_IDLE, h.state_retained);
        // It has to give up soon, as the battery drains meanwhile
        TEST_ASSERT_LESS_THAN(700, sim_ms);
        if(state == SIM_DEAD) continue;
        // The images of the UI are rotated
        const stIT8951_ImageInfo_t info = {.rotation = IT8951_ROTATION_MODE_90, .bpp = IT8951_COLOR_DEPTH_BPP_4BIT};
        TEST_ASSERT_TRUE(it8951_write_packed_pixels(&h, &info, &(stRectangle_t){0, 0, 8, 8}, (uint8_t[32]){0}, 64));
    }

    // The rest of a long reply isn't taken for the next one
    memset(&sim, 0, sizeof(sim));
    sim.state = SIM_REPLY;
    for(int i = 0; i < 20; i++) sim.reply[i] = 0x1111*(i % 15 + 1);
    sim.reply_len = 20;
    sim.reply_pos = 6;
    TEST_ASSERT_TRUE(it8951_init(&h));
    TEST_ASSERT_EQUAL(1872, h.panel_area.width);
    TEST_ASSERT_EQUAL(1404, h.panel_area.height);

    // Without the function it's just as before
    memset(&sim, 0, sizeof(sim));
    sim.state = SIM_IMAGE;
    h.get_hrdy = NULL;
    TEST_ASSERT_FALSE(it8951_init(&h));
    TEST_ASSERT_EQUAL(0, sim.transfers);
}

static int run_tests(void) {
    UNITY_BEGIN();

    RUN_TEST(test_send_command_multiple_args);
    RUN_TEST(test_write_data_multiple_args);
    RUN_TEST(test_read_data_multiple_args);
    RUN_TEST(test_hrdy_timeout);
    RUN_TEST(test_background_write);
    RUN_TEST(test_release);
    RUN_TEST(test_rotated_bounds);
    RUN_TEST(test_rectangle_union);
    RUN_TEST(test_pack_pixels_multiple_args);

    return UNITY_END();
}

#ifdef ESP_PLATFORM
void app_main(void) {
    run_tests();
}
#else
int main(void) {
    return run_tests();
}
#endif
