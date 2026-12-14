/* OPENMPK3 — AT32F415 board support: matrix scan, ADC/mux, LED shift registers, OLED.
 * Same PCB/pin map as the STM32F070 variant (AT32F415 is pin-compatible); only the peripheral
 * registers differ. Timing mirrors the STM32 build. */
#include "mcu.h"
#include "board.h"
#include <string.h>

volatile uint32_t g_ticks;

/* ------------------------------------------------------------------ GPIO helpers */
static void pin_out(gpio_type *g, uint16_t pins, gpio_pull_type pull)
{
    gpio_init_type s; gpio_default_para_init(&s);
    s.gpio_pins = pins; s.gpio_mode = GPIO_MODE_OUTPUT; s.gpio_out_type = GPIO_OUTPUT_PUSH_PULL;
    s.gpio_pull = pull; s.gpio_drive_strength = GPIO_DRIVE_STRENGTH_STRONGER;
    gpio_init(g, &s);
}
static void pin_in(gpio_type *g, uint16_t pins, gpio_pull_type pull)
{
    gpio_init_type s; gpio_default_para_init(&s);
    s.gpio_pins = pins; s.gpio_mode = GPIO_MODE_INPUT; s.gpio_pull = pull;
    gpio_init(g, &s);
}
static void pin_analog(gpio_type *g, uint16_t pins)
{
    gpio_init_type s; gpio_default_para_init(&s);
    s.gpio_pins = pins; s.gpio_mode = GPIO_MODE_ANALOG;
    gpio_init(g, &s);
}
static void pin_af(gpio_type *g, uint16_t pins, gpio_pull_type pull)
{
    gpio_init_type s; gpio_default_para_init(&s);
    s.gpio_pins = pins; s.gpio_mode = GPIO_MODE_MUX; s.gpio_pull = pull;
    s.gpio_drive_strength = GPIO_DRIVE_STRENGTH_STRONGER;
    gpio_init(g, &s);
}
#define HI(g, p)  gpio_bits_set((g), (uint16_t)(1u << (p)))
#define LO(g, p)  gpio_bits_reset((g), (uint16_t)(1u << (p)))

/* SWJ configuration (1 = full swj without jtrst, 2 = swd only, 4 = all off).
 * PB3/PB4 are JTAG pins on this chip, so JTAG must be disabled before they can drive the LED chain. */
static void swj_set(uint32_t mode)
{
    IOMUX->remap_bit.swjtag_conf = mode;                     /* classic remap register, bits 26:24 */
    gpio_pin_remap_config(mode == 4 ? SWJTAG_MUX_100 : mode == 2 ? SWJTAG_MUX_010 : SWJTAG_MUX_001, TRUE);
}

/* ------------------------------------------------------------------ matrix (10 drive x 8 sense) */
#define MXQ 64
static mx_event_t mxq[MXQ];
static volatile uint8_t mx_head, mx_tail;
static uint8_t mx_state[10], mx_line;
#define DRIVE_LOW_C8  ((uint16_t)(1u << 8))     /* PC8..PC15 */
#define DRIVE_LOW_C15 ((uint16_t)(1u << 15))

bool matrix_pop(mx_event_t *e)
{
    if (mx_tail == mx_head) return false;
    *e = mxq[mx_tail]; mx_tail = (uint8_t)((mx_tail + 1) % MXQ);
    return true;
}

static inline void matrix_step(void)
{
    uint8_t bits = (uint8_t)~(gpio_input_data_read(GPIOC) >> 8);   /* 1 = closed */
    uint8_t ch = bits ^ mx_state[mx_line];
    if (ch) {
        mx_state[mx_line] = bits;
        uint8_t nh = (uint8_t)((mx_head + 1) % MXQ);
        if (nh != mx_tail) { mxq[mx_head] = (mx_event_t){ mx_line, bits, ch, g_ticks }; mx_head = nh; }
    }
    gpio_bits_set(GPIOC, 0x00FF);                                   /* all lines high */
    gpio_bits_set(GPIOB, GPIO_PINS_8 | GPIO_PINS_9);
    mx_line = (uint8_t)((mx_line + 1) % 10);
    if (mx_line < 8) gpio_bits_reset(GPIOC, (uint16_t)(1u << mx_line));
    else gpio_bits_reset(GPIOB, (uint16_t)(1u << mx_line));         /* PB8 / PB9 */
}

/* ------------------------------------------------------------------ ADC + 74HC4051 */
#define SEQ 3                 /* conversion cycles per mux step (first one settles the 4051) */
#define NCH 5                 /* ADC channels PA0..PA4 */
static volatile uint16_t adc_buf[SEQ * NCH];
static volatile uint16_t slot[3][8];     /* [PA0 knobA, PA1 knobB, PA2 pads][mux addr] */
static volatile uint16_t joy[2];
static uint8_t mux_addr;
static const uint8_t KNOB_MUX[8] = { 3, 0, 1, 2, 5, 7, 6, 4 };   /* K1..K8 and pad1..8 -> 4051 input */

uint16_t knob_a(int k)   { return slot[0][KNOB_MUX[k & 7]]; }
uint16_t knob_b(int k)   { return slot[1][KNOB_MUX[k & 7]]; }
uint16_t pad_raw(int p)  { return slot[2][KNOB_MUX[p & 7]]; }
uint16_t joy_raw(int a)  { return joy[a & 1]; }
bool     pedal_down(void) { return !(gpio_input_data_read(GPIOA) & GPIO_PINS_5); }

static void adc_start_block(void)
{
    dma_channel_enable(DMA1_CHANNEL1, FALSE);
    dma_flag_clear(DMA1_FDT1_FLAG);
    dma_data_number_set(DMA1_CHANNEL1, SEQ * NCH);
    dma_channel_enable(DMA1_CHANNEL1, TRUE);
    adc_ordinary_software_trigger_enable(ADC1, TRUE);
}

static inline void adc_step(void)
{
    if (dma_flag_get(DMA1_FDT1_FLAG) != SET) return;
    dma_flag_clear(DMA1_FDT1_FLAG);
    adc_flag_clear(ADC1, ADC_CCE_FLAG);
    uint8_t done = mux_addr;
    mux_addr = (uint8_t)((mux_addr + 1) & 7);
    gpio_port_write(GPIOB, (uint16_t)((gpio_output_data_read(GPIOB) & ~7u) | mux_addr));
    /* average the settled cycles (skip the first: the 4051 was just addressed) */
    uint32_t acc[NCH] = { 0 };
    for (int s = 1; s < SEQ; s++) for (int c = 0; c < NCH; c++) acc[c] += adc_buf[s * NCH + c];
    for (int c = 0; c < 3; c++) slot[c][done] = (uint16_t)(acc[c] / (SEQ - 1));
    if (done == 0) joy[0] = (uint16_t)(acc[3] / (SEQ - 1));   /* stock samples PA3 only at mux 0 */
    joy[1] = (uint16_t)(acc[4] / (SEQ - 1));
    adc_start_block();
}

static void adc_init(void)
{
    crm_periph_clock_enable(CRM_GPIOA_PERIPH_CLOCK, TRUE);
    pin_analog(GPIOA, GPIO_PINS_0 | GPIO_PINS_1 | GPIO_PINS_2 | GPIO_PINS_3 | GPIO_PINS_4);

    crm_periph_clock_enable(CRM_ADC1_PERIPH_CLOCK, TRUE);
    crm_adc_clock_div_set(CRM_ADC_DIV_4);                     /* 48 MHz / 4 = 12 MHz (close to the stock 14 MHz) */
    adc_reset(ADC1);

    adc_base_config_type base;
    adc_base_default_para_init(&base);
    base.sequence_mode = TRUE;
    base.repeat_mode = FALSE;                              /* one explicit block per mux step */
    base.data_align = ADC_RIGHT_ALIGNMENT;
    base.ordinary_channel_length = (uint8_t)(SEQ * NCH);
    adc_base_config(ADC1, &base);
    for (int s = 0; s < SEQ * NCH; s++)
        adc_ordinary_channel_set(ADC1, (adc_channel_select_type)(s % NCH), (uint8_t)(s + 1), ADC_SAMPLETIME_41_5);
    adc_ordinary_conversion_trigger_set(ADC1, ADC12_ORDINARY_TRIG_SOFTWARE, TRUE);
    adc_dma_mode_enable(ADC1, TRUE);
    adc_enable(ADC1, TRUE);
    adc_calibration_init(ADC1);
    for (uint32_t t = 0; adc_calibration_init_status_get(ADC1) != RESET && t < 1000000u; t++) { }
    adc_calibration_start(ADC1);
    for (uint32_t t = 0; adc_calibration_status_get(ADC1) != RESET && t < 1000000u; t++) { }

    crm_periph_clock_enable(CRM_DMA1_PERIPH_CLOCK, TRUE);
    dma_init_type d;
    dma_reset(DMA1_CHANNEL1);
    dma_default_para_init(&d);
    d.buffer_size = SEQ * NCH;
    d.direction = DMA_DIR_PERIPHERAL_TO_MEMORY;
    d.memory_base_addr = (uint32_t)adc_buf;
    d.memory_data_width = DMA_MEMORY_DATA_WIDTH_HALFWORD;
    d.memory_inc_enable = TRUE;
    d.peripheral_base_addr = (uint32_t)&ADC1->odt;
    d.peripheral_data_width = DMA_PERIPHERAL_DATA_WIDTH_HALFWORD;
    d.peripheral_inc_enable = FALSE;
    d.priority = DMA_PRIORITY_HIGH;
    d.loop_mode_enable = FALSE;                                /* restarted for every mux step */
    dma_init(DMA1_CHANNEL1, &d);
    adc_start_block();
}

/* ------------------------------------------------------------------ LEDs: 3x 74HC595, bit-banged
 * PB3 = shift clock, PB5 = data, PB4 = latch. The JTAG pins are freed in board_init() (SWD stays on). */
static volatile uint8_t led_level[LED_COUNT];
static uint8_t led_frame, led_phase;
void led_set(int n, uint8_t level) { if (n >= 0 && n < LED_COUNT) led_level[n] = level > 32 ? 32 : level; }

static inline void led_byte(uint8_t v)
{
    for (int b = 7; b >= 0; b--) {
        if (v & (1u << b)) gpio_bits_set(GPIOB, GPIO_PINS_5); else gpio_bits_reset(GPIOB, GPIO_PINS_5);
        gpio_bits_set(GPIOB, GPIO_PINS_3);
        gpio_bits_reset(GPIOB, GPIO_PINS_3);
    }
}

static inline void led_step(void)
{
    if (led_phase == 0) {
        uint8_t b[3] = { 0xFF, 0xFF, 0xFF };              /* bit = 0 -> LED on */
        for (int n = 0; n < LED_COUNT; n++) if (led_frame < led_level[n]) b[n >> 3] &= (uint8_t)~(1u << (n & 7));
        gpio_bits_reset(GPIOB, GPIO_PINS_4);              /* latch low */
        led_byte(b[0]); led_byte(b[1]); led_byte(b[2]);
        led_phase = 1;
    } else {
        gpio_bits_set(GPIOB, GPIO_PINS_4);                /* latch high */
        led_frame = (uint8_t)((led_frame + 1) & 31);
        led_phase = 0;
    }
}

static void led_init(void)
{
    pin_out(GPIOB, GPIO_PINS_3, GPIO_PULL_NONE);
    pin_out(GPIOB, GPIO_PINS_4, GPIO_PULL_UP);
    pin_out(GPIOB, GPIO_PINS_5, GPIO_PULL_NONE);
    HI(GPIOB, 4);
    pin_out(GPIOB, GPIO_PINS_7, GPIO_PULL_UP); LO(GPIOB, 7);
}

/* ------------------------------------------------------------------ OLED on hardware SPI2 (PB13=clk, PB15=mosi) */
uint8_t oled_fb[OLED_W * OLED_H / 8];
static uint8_t oled_state;

static bool oled_wait_tx(void)
{
    for (uint32_t t = 0; t < 200000u; t++)
        if (spi_i2s_flag_get(SPI2, SPI_I2S_TDBE_FLAG) == SET) return true;
    return false;
}
static bool oled_wait_idle(void)
{
    for (uint32_t t = 0; t < 400000u; t++)
        if (spi_i2s_flag_get(SPI2, SPI_I2S_BF_FLAG) == RESET) return true;
    return false;
}

static void oled_send(const uint8_t *p, int n)
{
    for (int i = 0; i < n; i++) {
        if (!oled_wait_tx()) return;                      /* never freeze the main loop on a stuck SPI */
        spi_i2s_data_transmit(SPI2, p[i]);
    }
    oled_wait_idle();
}

static void oled_cmd(const uint8_t *c, int n)
{
    LO(GPIOB, 14); LO(GPIOB, 12);                         /* PB14 = DC, PB12 = CS */
    oled_send(c, n);
    HI(GPIOB, 12);
}

bool oled_busy(void) { return oled_state != 0; }

void oled_flush(void)
{
    if (oled_busy()) return;
    /* The 128x32 glass is wired to one half of the controller RAM and the stock firmware never sets a
     * page window: it sends the 512-byte frame once per refresh, so the RAM pointer alternates between
     * pages 0-3 and 4-7. Send the frame to both halves with an explicit full window (as the STM32 build
     * does) so the visible half is always filled. */
    static const uint8_t win[] = { 0x21, 0x00, 0x7F, 0x22, 0x00, 0x07 };
    oled_cmd(win, sizeof win);
    HI(GPIOB, 14); LO(GPIOB, 12);
    oled_state = 1;
    oled_send(oled_fb, (int)sizeof oled_fb);
    oled_send(oled_fb, (int)sizeof oled_fb);
    HI(GPIOB, 12);
    oled_state = 0;
}

static void delay_ms(uint32_t ms) { uint32_t t = g_ms; while (g_ms - t < ms) { } }

static void oled_init(void)
{
    crm_periph_clock_enable(CRM_SPI2_PERIPH_CLOCK, TRUE);
    pin_af(GPIOB, GPIO_PINS_13 | GPIO_PINS_15, GPIO_PULL_UP);   /* SPI2 sck=PB13, mosi=PB15 */
    pin_out(GPIOB, GPIO_PINS_10, GPIO_PULL_UP);                 /* reset */
    pin_out(GPIOB, GPIO_PINS_12, GPIO_PULL_UP);                 /* cs */
    pin_out(GPIOB, GPIO_PINS_14, GPIO_PULL_UP);                 /* dc */
    HI(GPIOB, 12);

    spi_init_type s;
    spi_default_para_init(&s);
    s.transmission_mode = SPI_TRANSMIT_HALF_DUPLEX_TX;
    s.master_slave_mode = SPI_MODE_MASTER;
    s.mclk_freq_division = SPI_MCLK_DIV_8;                /* 48 MHz / 8 = 6 MHz */
    s.first_bit_transmission = SPI_FIRST_BIT_MSB;
    s.frame_bit_num = SPI_FRAME_8BIT;
    s.clock_polarity = SPI_CLOCK_POLARITY_LOW;
    s.clock_phase = SPI_CLOCK_PHASE_1EDGE;
    s.cs_mode_selection = SPI_CS_SOFTWARE_MODE;
    spi_init(SPI2, &s);
    spi_enable(SPI2, TRUE);

    LO(GPIOB, 10); delay_ms(3); HI(GPIOB, 10); delay_ms(3);
    static const uint8_t init[] = {   /* identical to stock v1.26 */
        0xAE, 0x00, 0x10, 0x40, 0x81, 0xCF, 0xA6, 0xA4, 0xA8, 0x3F, 0xD3, 0x00, 0xD5, 0x80,
        0xD9, 0xF1, 0xDA, 0x02, 0xDB, 0x20, 0x20, 0x00, 0xA1, 0xC8, 0x8D, 0x14, 0xAF };
    oled_cmd(init, sizeof init);
    memset(oled_fb, 0, sizeof oled_fb);
    oled_flush();
}

/* ------------------------------------------------------------------ clock in on TE1 debug header
 * PA13 (SWDIO) = clock, PA14 (SWCLK) = reset. Only reconfigured away from SWD when enabled.
 * Default polarity assumes an NPN transistor input stage (pulse pulls the pin low). */
static volatile bool clk_en, clk_inv;
static uint8_t clk_prev, rst_prev;
static volatile uint32_t clk_last_ts;
#define CLKQ 8
static volatile uint32_t clkq[CLKQ]; static volatile uint8_t clk_head, clk_tail;
static volatile uint8_t rst_pending;
static volatile bool clkout_en;

void clockin_enable(bool on, bool transistor, bool pin2_out)
{
    static int8_t last_on = -1, last_tr = -1, last_p2 = -1;
    if (last_on == on && last_tr == transistor && last_p2 == pin2_out) return;
    last_on = on; last_tr = transistor; last_p2 = pin2_out;
    clk_en = false; clkout_en = false;
    uint32_t pull = transistor ? GPIO_PULL_UP : GPIO_PULL_DOWN;
    if (on) {
        swj_set(4);                                       /* free PA13/PA14 from SWD */
        pin_in(GPIOA, GPIO_PINS_13, (gpio_pull_type)pull);
    } else {
        swj_set(2);                                       /* SWD back on (JTAG stays off) */
    }
    if (pin2_out) { LO(GPIOA, 14); pin_out(GPIOA, GPIO_PINS_14, GPIO_PULL_NONE); clkout_en = true; }
    else if (on) pin_in(GPIOA, GPIO_PINS_14, (gpio_pull_type)pull);
    clk_prev = rst_prev = 0; clk_head = clk_tail = 0; rst_pending = 0;
    clk_inv = transistor; clk_en = on;
}

void clockout_set(bool high) { if (clkout_en) { if (high) HI(GPIOA, 14); else LO(GPIOA, 14); } }

bool clockin_pop(uint32_t *ts)
{
    if (clk_tail == clk_head) return false;
    *ts = clkq[clk_tail]; clk_tail = (uint8_t)((clk_tail + 1) % CLKQ); return true;
}
bool clockin_reset_pop(void) { if (!rst_pending) return false; rst_pending = 0; return true; }

static inline void clockin_step(void)
{
    uint32_t idt = gpio_input_data_read(GPIOA);
    uint8_t c = (uint8_t)((idt >> 13) & 1), r = (uint8_t)((idt >> 14) & 1);
    if (clk_inv) { c ^= 1; r ^= 1; }              /* active = pin low */
    if (c && !clk_prev && g_ticks - clk_last_ts >= 50) {
        clk_last_ts = g_ticks;
        uint8_t n = (uint8_t)((clk_head + 1) % CLKQ);
        if (n != clk_tail) { clkq[clk_head] = g_ticks; clk_head = n; }
    }
    if (!clkout_en && r && !rst_prev) rst_pending = 1;
    clk_prev = c; rst_prev = r;
}

/* Probe free pins: read each with pull-up then pull-down. 0 = free, 1 = tied low, 2 = tied high, 3 = odd.
 * Inputs only, so harmless. SWD pins are restored afterwards unless clock-in owns them. */
static const struct { gpio_type *g; uint8_t pin; } PROBE[] = {
    { GPIOA, 13 }, { GPIOA, 14 }, { GPIOA, 8 }, { GPIOA, 9 }, { GPIOA, 10 }, { GPIOA, 15 },
    { GPIOB, 6 }, { GPIOB, 11 }, { GPIOD, 2 }, { GPIOA, 6 }, { GPIOA, 7 } };
int board_probe_pins(uint8_t *out)
{
    crm_periph_clock_enable(CRM_GPIOD_PERIPH_CLOCK, TRUE);
    int n = (int)(sizeof PROBE / sizeof PROBE[0]);
    for (int i = 0; i < n; i++) {
        gpio_type *g = PROBE[i].g; int p = PROBE[i].pin;
        if (clkout_en && g == GPIOA && p == 14) { out[i] = 0; continue; }
        uint32_t cfglr = g->cfglr, cfghr = g->cfghr, odt = g->odt;
        pin_in(g, (uint16_t)(1u << p), GPIO_PULL_UP);   for (volatile int d = 0; d < 2000; d++) { }
        int up = (gpio_input_data_read(g) >> p) & 1;
        pin_in(g, (uint16_t)(1u << p), GPIO_PULL_DOWN); for (volatile int d = 0; d < 2000; d++) { }
        int dn = (gpio_input_data_read(g) >> p) & 1;
        g->cfglr = cfglr; g->cfghr = cfghr; g->odt = odt;   /* restore exactly */
        out[i] = (uint8_t)(up && !dn ? 0 : !up && !dn ? 1 : up && dn ? 2 : 3);
    }
    return n;
}

/* ------------------------------------------------------------------ 50 kHz tick */
void TMR3_GLOBAL_IRQHandler(void)
{
    tmr_flag_clear(TMR3, TMR_OVF_FLAG);
    g_ticks++;
    matrix_step();
    if (clk_en) clockin_step();
    static uint8_t div;
    if (++div == 5) { div = 0; led_step(); adc_step(); }
}

void board_init(void)
{
    crm_periph_clock_enable(CRM_GPIOA_PERIPH_CLOCK, TRUE);
    crm_periph_clock_enable(CRM_GPIOB_PERIPH_CLOCK, TRUE);
    crm_periph_clock_enable(CRM_GPIOC_PERIPH_CLOCK, TRUE);
    crm_periph_clock_enable(CRM_IOMUX_PERIPH_CLOCK, TRUE);
    swj_set(2);                                        /* SWD on, JTAG off: frees PB3/PB4 for the LEDs */

    /* matrix: PC0..7 + PB8/9 drive (push-pull, idle high), PC8..15 sense with pull-ups */
    gpio_bits_set(GPIOC, 0x00FF); gpio_bits_set(GPIOB, GPIO_PINS_8 | GPIO_PINS_9);
    pin_out(GPIOC, GPIO_PINS_0 | GPIO_PINS_1 | GPIO_PINS_2 | GPIO_PINS_3 | GPIO_PINS_4 |
                   GPIO_PINS_5 | GPIO_PINS_6 | GPIO_PINS_7, GPIO_PULL_NONE);
    pin_out(GPIOB, GPIO_PINS_8 | GPIO_PINS_9, GPIO_PULL_NONE);
    pin_in(GPIOC, GPIO_PINS_8 | GPIO_PINS_9 | GPIO_PINS_10 | GPIO_PINS_11 | GPIO_PINS_12 |
                  GPIO_PINS_13 | GPIO_PINS_14 | GPIO_PINS_15, GPIO_PULL_UP);
    for (int p = 0; p < 3; p++) pin_out(GPIOB, (uint16_t)(1u << p), GPIO_PULL_NONE);   /* 4051 ADDR0..2 */
    pin_in(GPIOA, GPIO_PINS_5, GPIO_PULL_UP);                                          /* sustain pedal */
    led_init();
    oled_init();
    /* bring-up marker: if the display works at all, it shows this until ui_boot() draws the real UI */
    memset(oled_fb, 0x00, sizeof oled_fb);
    for (int y = 0; y < OLED_H; y++)
        for (int x = 0; x < OLED_W; x++)
            if ((x / 16 + y / 8) & 1) oled_fb[(y / 8) * OLED_W + x] |= (uint8_t)(1u << (y & 7));
    oled_flush();
    adc_init();

    /* TIM3: 48 MHz / 960 = 50 kHz */
    crm_periph_clock_enable(CRM_TMR3_PERIPH_CLOCK, TRUE);
    tmr_base_init(TMR3, 959, 0);
    tmr_interrupt_enable(TMR3, TMR_OVF_INT, TRUE);
    nvic_irq_enable(TMR3_GLOBAL_IRQn, 1, 0);
    tmr_counter_enable(TMR3, TRUE);

    delay_ms(1);
    HI(GPIOB, 7);                                                  /* LED power enable */
}
