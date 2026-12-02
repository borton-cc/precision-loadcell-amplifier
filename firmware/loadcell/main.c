/*
 * precision-loadcell-amplifier firmware
 * STM32G030F6P6 (TSSOP-20) + ADS1232 (gain 128 strapped, AIN1, TEMP off)
 *
 * Pin map (from the schematic):
 *   PA0  (pin 7)  -> ADS1232 SPEED   low = 10 SPS (50/60 Hz notches), high = 80 SPS
 *   PA4  (pin 11) -> ADS1232 PDWN    high = run
 *   PA5  (pin 12) -> ADS1232 SCLK    bit-banged (needs the 25th/26th clocks)
 *   PA6  (pin 13) <- ADS1232 DRDY/DOUT
 *   PA7  (pin 14)    not connected: left in analog mode, NEVER used as SPI MOSI
 *   PA2/PA3 (pins 9/10)   USART2 TX/RX, 115200 8N1, J3.3 / J3.4
 *   PA9/PA10 (pins 16/17) I2C1 SCL/SDA slave 0x2A (PA11/PA12 remapped), J3.6 / J3.5
 *   PB0  (pin 15) -> status LED D3 (active high). PA8/PB1/PB2 share the pin: left analog.
 *   SWD on J4 (PA13/PA14), NRST on J4.4.
 *
 * Clock: HSI16, no PLL. The ADC has its own 4.9152 MHz crystal.
 *
 * Signal chain in firmware:
 *   raw 24-bit -> median of 5 (spike reject) -> 1st-order IIR (k = 1/2^shift)
 *   with step bypass (a real load change > step threshold resets the IIR so it
 *   settles in ~5 samples instead of the IIR time constant) -> zero / scale.
 *
 * UART commands (end with Enter):
 *   ?        help                 t        tare (zero = current filtered value)
 *   c <g>    calibrate span with a known weight of <g> grams on the cell
 *   s        save zero/scale/filter to flash        d   show settings
 *   o        ADS1232 offset self-calibration        f   toggle 10 / 80 SPS
 *   k <n>    IIR strength 0..7 (0 = off, default 3)
 *   p <cnt>  step-bypass threshold in counts (0 = off)
 *   q        stream on/off        n   noise report over the last 64 samples
 *   Stream (CSV, one line per sample): ms,raw,median,filtered,weight_g
 *
 * I2C slave 0x2A, register pointer auto-increments, little-endian:
 *   0x00 int32 weight in mg        0x04 int32 filtered counts
 *   0x08 int32 last raw counts     0x0C u8 status (b0 valid, b1 calibrated,
 *                                       b2 ADC timeout, b3 80 SPS)
 *   0x0D u8 sample counter         0x10 command (write): 1 tare, 2 self-cal, 3 save
 *
 * Build: needs the CMSIS device header stm32g0xx.h (STM32CubeG0) with
 * -DSTM32G030xx, the usual startup file and a linker script. The last flash
 * page (0x08007800, 2 KB) holds the calibration: keep the image below 30 KB.
 */

#include "stm32g0xx.h"
#include <stdint.h>
#include <stdbool.h>
#include <string.h>

#define F_CPU          16000000UL
#define UART_BAUD      115200UL
#define I2C_ADDR       0x2A

#define PIN_SPEED      0   /* PA0 */
#define PIN_PDWN       4   /* PA4 */
#define PIN_SCLK       5   /* PA5 */
#define PIN_DOUT       6   /* PA6 */
#define PIN_LED        0   /* PB0 */

#define CAL_PAGE       15u
#define CAL_ADDR       (0x08000000UL + CAL_PAGE * 2048UL)
#define CAL_MAGIC      0x4C43414CUL  /* "LCAL" */

/* ------------------------------------------------------------------ */
/* time                                                                 */
/* ------------------------------------------------------------------ */
static volatile uint32_t g_ms;
void SysTick_Handler(void) { g_ms++; }
static void delay_ms(uint32_t ms) { uint32_t t = g_ms; while ((g_ms - t) < ms) {} }

/* ------------------------------------------------------------------ */
/* GPIO helpers                                                         */
/* ------------------------------------------------------------------ */
enum { MODE_IN = 0, MODE_OUT = 1, MODE_AF = 2, MODE_ANALOG = 3 };

static void pin_mode(GPIO_TypeDef *g, uint32_t pin, uint32_t mode)
{
    g->MODER = (g->MODER & ~(3UL << (pin * 2))) | (mode << (pin * 2));
}
static void pin_af(GPIO_TypeDef *g, uint32_t pin, uint32_t af)
{
    uint32_t i = pin >> 3, sh = (pin & 7) * 4;
    g->AFR[i] = (g->AFR[i] & ~(0xFUL << sh)) | (af << sh);
    pin_mode(g, pin, MODE_AF);
}
static inline void pin_hi(GPIO_TypeDef *g, uint32_t pin) { g->BSRR = 1UL << pin; }
static inline void pin_lo(GPIO_TypeDef *g, uint32_t pin) { g->BRR = 1UL << pin; }
static inline bool pin_rd(GPIO_TypeDef *g, uint32_t pin) { return (g->IDR >> pin) & 1UL; }

/* ------------------------------------------------------------------ */
/* UART (USART2)                                                        */
/* ------------------------------------------------------------------ */
static volatile uint8_t rx_buf[64];
static volatile uint8_t rx_head, rx_tail;

void USART2_IRQHandler(void)
{
    uint32_t isr = USART2->ISR;
    if (isr & USART_ISR_ORE) USART2->ICR = USART_ICR_ORECF;
    if (isr & USART_ISR_RXNE_RXFNE) {
        uint8_t c = (uint8_t)USART2->RDR;
        uint8_t n = (uint8_t)((rx_head + 1) % sizeof rx_buf);
        if (n != rx_tail) { rx_buf[rx_head] = c; rx_head = n; }
    }
}

static void uart_putc(char c)
{
    while (!(USART2->ISR & USART_ISR_TXE_TXFNF)) {}
    USART2->TDR = (uint8_t)c;
}
static void uart_puts(const char *s) { while (*s) uart_putc(*s++); }
static void uart_int(int32_t v)
{
    char b[12]; int i = 0; uint32_t u;
    if (v < 0) { uart_putc('-'); u = (uint32_t)(-(v + 1)) + 1u; } else u = (uint32_t)v;
    do { b[i++] = (char)('0' + u % 10); u /= 10; } while (u);
    while (i) uart_putc(b[--i]);
}
/* milli-units as d.ddd */
static void uart_milli(int32_t m)
{
    if (m < 0) { uart_putc('-'); m = -m; }
    uart_int(m / 1000);
    uart_putc('.');
    int32_t f = m % 1000;
    uart_putc((char)('0' + f / 100)); uart_putc((char)('0' + (f / 10) % 10)); uart_putc((char)('0' + f % 10));
}

/* ------------------------------------------------------------------ */
/* settings / calibration (flash, last page)                            */
/* ------------------------------------------------------------------ */
typedef struct {
    uint32_t magic;
    int32_t  zero;          /* counts at no load                 */
    float    scale;         /* grams per count (0 = uncalibrated) */
    uint32_t iir_shift;     /* 0..7                              */
    int32_t  step_thr;      /* counts, 0 = off                   */
    uint32_t reserved[2];
    uint32_t check;
} cal_t;                    /* 32 bytes = 4 double-words          */

static cal_t cal;

static uint32_t cal_sum(const cal_t *c)
{
    const uint32_t *w = (const uint32_t *)c; uint32_t s = 0xA5A5A5A5UL;
    for (unsigned i = 0; i < (sizeof *c / 4) - 1; i++) s = (s << 1 | s >> 31) ^ w[i];
    return s;
}

static void cal_defaults(void)
{
    memset(&cal, 0, sizeof cal);
    cal.magic = CAL_MAGIC; cal.iir_shift = 3; cal.step_thr = 20000;
}

static void cal_load(void)
{
    const cal_t *f = (const cal_t *)CAL_ADDR;
    if (f->magic == CAL_MAGIC && f->check == cal_sum(f) && f->iir_shift <= 7) cal = *f;
    else cal_defaults();
}

static bool cal_save(void)
{
    cal.magic = CAL_MAGIC; cal.check = cal_sum(&cal);
    __disable_irq();
    FLASH->KEYR = 0x45670123UL; FLASH->KEYR = 0xCDEF89ABUL;
    while (FLASH->SR & FLASH_SR_BSY1) {}
    FLASH->SR = FLASH_SR_EOP | FLASH_SR_OPERR | FLASH_SR_PROGERR | FLASH_SR_WRPERR |
                FLASH_SR_PGAERR | FLASH_SR_SIZERR | FLASH_SR_PGSERR | FLASH_SR_MISERR |
                FLASH_SR_FASTERR;
    FLASH->CR = FLASH_CR_PER | (CAL_PAGE << FLASH_CR_PNB_Pos);
    FLASH->CR |= FLASH_CR_STRT;
    while (FLASH->SR & FLASH_SR_BSY1) {}
    FLASH->CR = FLASH_CR_PG;
    const uint32_t *src = (const uint32_t *)&cal;
    volatile uint32_t *dst = (volatile uint32_t *)CAL_ADDR;
    for (unsigned i = 0; i < sizeof cal / 4; i += 2) {
        dst[i] = src[i];
        __ISB();
        dst[i + 1] = src[i + 1];
        while (FLASH->SR & FLASH_SR_BSY1) {}
    }
    FLASH->CR = 0;
    FLASH->CR = FLASH_CR_LOCK;
    __enable_irq();
    return memcmp((const void *)CAL_ADDR, &cal, sizeof cal) == 0;
}

/* ------------------------------------------------------------------ */
/* ADS1232                                                              */
/* ------------------------------------------------------------------ */
static bool fast_mode;      /* SPEED high = 80 SPS */

static inline void sclk_pulse_delay(void) { __NOP(); __NOP(); __NOP(); __NOP(); }

static inline bool ads_ready(void) { return !pin_rd(GPIOA, PIN_DOUT); }

/* Read one result. extra = 1 forces DRDY high (25 clocks);
 * extra = 2 also starts an offset self-calibration (26 clocks). */
static int32_t ads_read(unsigned extra)
{
    uint32_t v = 0;
    for (int i = 0; i < 24; i++) {
        pin_hi(GPIOA, PIN_SCLK); sclk_pulse_delay();
        v = (v << 1) | (pin_rd(GPIOA, PIN_DOUT) ? 1u : 0u);
        pin_lo(GPIOA, PIN_SCLK); sclk_pulse_delay();
    }
    for (unsigned i = 0; i < extra; i++) {
        pin_hi(GPIOA, PIN_SCLK); sclk_pulse_delay();
        pin_lo(GPIOA, PIN_SCLK); sclk_pulse_delay();
    }
    if (v & 0x800000UL) v |= 0xFF000000UL;
    return (int32_t)v;
}

static bool ads_wait_ready(uint32_t timeout_ms)
{
    uint32_t t = g_ms;
    while (!ads_ready()) if ((g_ms - t) > timeout_ms) return false;
    return true;
}

/* Self-calibration: read a result with 26 clocks, then wait for the
 * calibration to finish (DRDY low again). Throws the result away. */
static bool ads_selfcal(void)
{
    if (!ads_wait_ready(1000)) return false;
    (void)ads_read(2);
    return ads_wait_ready(2000);
}

static bool ads_start(void)
{
    pin_lo(GPIOA, PIN_SCLK);
    if (fast_mode) pin_hi(GPIOA, PIN_SPEED); else pin_lo(GPIOA, PIN_SPEED);
    pin_lo(GPIOA, PIN_PDWN); delay_ms(5);
    pin_hi(GPIOA, PIN_PDWN);
    delay_ms(50);           /* crystal start-up */
    return ads_selfcal();
}

/* ------------------------------------------------------------------ */
/* filtering                                                            */
/* ------------------------------------------------------------------ */
static int32_t med_buf[5]; static unsigned med_n, med_i;
static int64_t iir_q16; static bool iir_init;
static unsigned settle;     /* samples to discard after a mode change */

#define HIST 64
static int32_t hist_raw[HIST], hist_filt[HIST]; static unsigned hist_i, hist_n;

static void filter_reset(void) { med_n = med_i = 0; iir_init = false; hist_n = hist_i = 0; }

static int32_t median5(int32_t x)
{
    med_buf[med_i] = x; med_i = (med_i + 1) % 5; if (med_n < 5) med_n++;
    int32_t s[5]; unsigned n = med_n;
    memcpy(s, med_buf, sizeof s);
    for (unsigned i = 1; i < n; i++) {          /* insertion sort, n <= 5 */
        int32_t k = s[i]; int j = (int)i - 1;
        while (j >= 0 && s[j] > k) { s[j + 1] = s[j]; j--; }
        s[j + 1] = k;
    }
    return s[n / 2];
}

static int32_t iir(int32_t x)
{
    int64_t xq = (int64_t)x << 16;
    int32_t y = (int32_t)(iir_q16 >> 16);
    int32_t d = x - y; if (d < 0) d = -d;
    if (!iir_init || cal.iir_shift == 0 || (cal.step_thr > 0 && d > cal.step_thr)) {
        iir_q16 = xq; iir_init = true;
    } else {
        iir_q16 += (xq - iir_q16) >> cal.iir_shift;
    }
    return (int32_t)(iir_q16 >> 16);
}

static int32_t counts_to_mg(int32_t counts)
{
    return (int32_t)((float)(counts - cal.zero) * cal.scale * 1000.0f);
}

/* ------------------------------------------------------------------ */
/* I2C1 slave                                                           */
/* ------------------------------------------------------------------ */
#define REG_SIZE 0x11
static volatile uint8_t i2c_regs[REG_SIZE];  /* written by main, IRQs off */
static uint8_t i2c_tx[REG_SIZE];
static volatile uint8_t i2c_ptr; static volatile bool i2c_first;
static volatile uint8_t i2c_cmd;              /* pending command, 0 = none */

void I2C1_IRQHandler(void)
{
    uint32_t isr = I2C1->ISR;
    if (isr & I2C_ISR_ADDR) {
        if (isr & I2C_ISR_DIR) {                 /* master reads: freeze a snapshot */
            for (unsigned i = 0; i < REG_SIZE; i++) i2c_tx[i] = i2c_regs[i];
            I2C1->ISR |= I2C_ISR_TXE;            /* flush TXDR */
        } else {
            i2c_first = true;
        }
        I2C1->ICR = I2C_ICR_ADDRCF;
    }
    if (isr & I2C_ISR_RXNE) {
        uint8_t b = (uint8_t)I2C1->RXDR;
        if (i2c_first) { i2c_ptr = b; i2c_first = false; }
        else { if (i2c_ptr == 0x10) i2c_cmd = b; i2c_ptr++; }
    }
    if (isr & I2C_ISR_TXIS) {
        I2C1->TXDR = (i2c_ptr < REG_SIZE) ? i2c_tx[i2c_ptr] : 0xFF;
        i2c_ptr++;
    }
    if (isr & I2C_ISR_NACKF) I2C1->ICR = I2C_ICR_NACKCF;
    if (isr & I2C_ISR_STOPF) I2C1->ICR = I2C_ICR_STOPCF;
}

static void put32(uint8_t *p, int32_t v)
{
    p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}

static void i2c_publish(int32_t mg, int32_t filt, int32_t raw, uint8_t status, uint8_t count)
{
    uint8_t t[REG_SIZE] = {0};
    put32(&t[0x00], mg); put32(&t[0x04], filt); put32(&t[0x08], raw);
    t[0x0C] = status; t[0x0D] = count;
    __disable_irq();
    for (unsigned i = 0; i < 0x10; i++) i2c_regs[i] = t[i];
    __enable_irq();
}

/* ------------------------------------------------------------------ */
/* hardware init                                                        */
/* ------------------------------------------------------------------ */
static void hw_init(void)
{
    SysTick_Config(F_CPU / 1000);

    RCC->IOPENR  |= RCC_IOPENR_GPIOAEN | RCC_IOPENR_GPIOBEN;
    RCC->APBENR1 |= RCC_APBENR1_USART2EN | RCC_APBENR1_I2C1EN;
    RCC->APBENR2 |= RCC_APBENR2_SYSCFGEN;

    /* pins 16/17 are PA11/PA12 by default: switch them to PA9/PA10 */
    SYSCFG->CFGR1 |= SYSCFG_CFGR1_PA11_RMP | SYSCFG_CFGR1_PA12_RMP;

    /* ADS1232 control. PA7 is deliberately not touched (stays analog). */
    pin_lo(GPIOA, PIN_SCLK); pin_lo(GPIOA, PIN_PDWN); pin_lo(GPIOA, PIN_SPEED);
    pin_mode(GPIOA, PIN_SCLK, MODE_OUT);
    pin_mode(GPIOA, PIN_PDWN, MODE_OUT);
    pin_mode(GPIOA, PIN_SPEED, MODE_OUT);
    pin_mode(GPIOA, PIN_DOUT, MODE_IN);

    /* LED on PB0 only */
    pin_lo(GPIOB, PIN_LED); pin_mode(GPIOB, PIN_LED, MODE_OUT);

    /* USART2: PA2 TX, PA3 RX, AF1 */
    GPIOA->PUPDR |= (1UL << (3 * 2));            /* pull-up on RX: idle high if J3 open */
    pin_af(GPIOA, 2, 1); pin_af(GPIOA, 3, 1);
    USART2->BRR = (F_CPU + UART_BAUD / 2) / UART_BAUD;
    USART2->CR1 = USART_CR1_TE | USART_CR1_RE | USART_CR1_RXNEIE_RXFNEIE | USART_CR1_UE;
    NVIC_EnableIRQ(USART2_IRQn);

    /* I2C1: PA9 SCL, PA10 SDA, AF6, open drain (4.7 k pull-ups on board) */
    GPIOA->OTYPER |= (1UL << 9) | (1UL << 10);
    pin_af(GPIOA, 9, 6); pin_af(GPIOA, 10, 6);
    I2C1->CR1 = 0;
    I2C1->TIMINGR = 0x00303D5BUL;                /* 100 kHz timing at 16 MHz (setup/hold) */
    I2C1->OAR1 = 0;
    I2C1->OAR1 = I2C_OAR1_OA1EN | ((uint32_t)I2C_ADDR << 1);
    I2C1->CR1 = I2C_CR1_ADDRIE | I2C_CR1_RXIE | I2C_CR1_TXIE | I2C_CR1_STOPIE |
                I2C_CR1_NACKIE | I2C_CR1_PE;
    NVIC_EnableIRQ(I2C1_IRQn);
}

/* ------------------------------------------------------------------ */
/* commands                                                             */
/* ------------------------------------------------------------------ */
static bool stream_on = true;
static bool adc_fault;
static int32_t last_raw, last_med, last_filt;
static uint32_t n_samples;

/* "500", "500.25", "-3" -> value x1000 */
static bool parse_milli(const char *s, int32_t *out)
{
    while (*s == ' ') s++;
    bool neg = false; if (*s == '-') { neg = true; s++; }
    if (*s < '0' || *s > '9') return false;
    int32_t ip = 0, fp = 0, fd = 0;
    while (*s >= '0' && *s <= '9') ip = ip * 10 + (*s++ - '0');
    if (*s == '.') { s++; while (*s >= '0' && *s <= '9') { if (fd < 3) { fp = fp * 10 + (*s - '0'); fd++; } s++; } }
    while (fd < 3) { fp *= 10; fd++; }
    *out = (ip * 1000 + fp) * (neg ? -1 : 1);
    return true;
}

static void show_settings(void)
{
    uart_puts("zero="); uart_int(cal.zero);
    uart_puts(" scale_ug_per_count="); uart_int((int32_t)(cal.scale * 1e6f));
    uart_puts(" iir_shift="); uart_int((int32_t)cal.iir_shift);
    uart_puts(" step_thr="); uart_int(cal.step_thr);
    uart_puts(fast_mode ? " rate=80SPS" : " rate=10SPS");
    uart_puts(cal.scale != 0.0f ? " calibrated\r\n" : " NOT calibrated\r\n");
}

static void noise_report(void)
{
    if (hist_n < 8) { uart_puts("# need more samples\r\n"); return; }
    for (int k = 0; k < 2; k++) {
        const int32_t *h = k ? hist_filt : hist_raw;
        int64_t sum = 0; int32_t mn = h[0], mx = h[0];
        for (unsigned i = 0; i < hist_n; i++) { sum += h[i]; if (h[i] < mn) mn = h[i]; if (h[i] > mx) mx = h[i]; }
        int32_t mean = (int32_t)(sum / (int64_t)hist_n);
        uint64_t sq = 0;
        for (unsigned i = 0; i < hist_n; i++) { int64_t d = h[i] - mean; sq += (uint64_t)(d * d); }
        uint64_t var = sq / hist_n, r = 0, b = 1ULL << 62;   /* integer sqrt */
        while (b > var) b >>= 2;
        while (b) { if (var >= r + b) { var -= r + b; r = (r >> 1) + b; } else r >>= 1; b >>= 2; }
        uart_puts(k ? "# filtered: " : "# raw:      ");
        uart_puts("n="); uart_int((int32_t)hist_n);
        uart_puts(" p-p="); uart_int(mx - mn);
        uart_puts(" rms="); uart_int((int32_t)r); uart_puts(" counts");
        if (cal.scale != 0.0f) {
            uart_puts("  p-p="); uart_milli((int32_t)((float)(mx - mn) * cal.scale * 1000.0f));
            uart_puts(" g rms="); uart_milli((int32_t)((float)r * cal.scale * 1000.0f)); uart_puts(" g");
        }
        uart_puts("\r\n");
    }
}

static void do_tare(void) { cal.zero = last_filt; uart_puts("# tared\r\n"); }

static void do_selfcal(void)
{
    uart_puts(ads_selfcal() ? "# offset self-cal done\r\n" : "# self-cal TIMEOUT\r\n");
    filter_reset();
}

static void do_save(void) { uart_puts(cal_save() ? "# saved\r\n" : "# save FAILED\r\n"); }

static void command(char *line)
{
    char c = line[0]; int32_t v;
    switch (c) {
    case '?': case 'h':
        uart_puts("# t tare | c <g> span cal | s save | d settings | o self-cal | f 10/80 SPS\r\n"
                  "# k <0..7> IIR | p <counts> step bypass | q stream | n noise\r\n");
        break;
    case 't': do_tare(); break;
    case 'c':
        if (!parse_milli(line + 1, &v) || v <= 0) { uart_puts("# usage: c 500\r\n"); break; }
        if (last_filt == cal.zero) { uart_puts("# no signal above zero: tare first, then load\r\n"); break; }
        cal.scale = ((float)v / 1000.0f) / (float)(last_filt - cal.zero);
        uart_puts("# span set\r\n"); show_settings();
        break;
    case 's': do_save(); break;
    case 'd': show_settings(); break;
    case 'o': do_selfcal(); break;
    case 'f':
        fast_mode = !fast_mode;
        if (fast_mode) pin_hi(GPIOA, PIN_SPEED); else pin_lo(GPIOA, PIN_SPEED);
        settle = 4; filter_reset();
        uart_puts(fast_mode ? "# 80 SPS (no 50/60 Hz notch)\r\n" : "# 10 SPS\r\n");
        break;
    case 'k':
        if (parse_milli(line + 1, &v) && v >= 0 && v <= 7000) { cal.iir_shift = (uint32_t)(v / 1000); show_settings(); }
        else uart_puts("# usage: k 3\r\n");
        break;
    case 'p':
        if (parse_milli(line + 1, &v) && v >= 0) { cal.step_thr = v / 1000; show_settings(); }
        else uart_puts("# usage: p 20000\r\n");
        break;
    case 'q': stream_on = !stream_on; break;
    case 'n': noise_report(); break;
    case 0: break;
    default: uart_puts("# ? for help\r\n");
    }
}

/* ------------------------------------------------------------------ */
/* main                                                                 */
/* ------------------------------------------------------------------ */
int main(void)
{
    hw_init();
    cal_load();
    uart_puts("\r\n# loadcell amp: ADS1232 gain 128, ? for help\r\n");
    show_settings();

    adc_fault = !ads_start();
    if (adc_fault) uart_puts("# ADS1232 not responding\r\n");
    settle = 1;

    char line[24]; unsigned llen = 0;
    uint32_t last_sample_ms = g_ms, led_off_at = 0;

    for (;;) {
        /* --- new conversion? --- */
        if (ads_ready()) {
            int32_t raw = ads_read(1);
            last_sample_ms = g_ms;
            adc_fault = false;
            if (settle) { settle--; }
            else {
                last_raw  = raw;
                last_med  = median5(raw);
                last_filt = iir(last_med);
                n_samples++;
                hist_raw[hist_i] = raw; hist_filt[hist_i] = last_filt;
                hist_i = (hist_i + 1) % HIST; if (hist_n < HIST) hist_n++;

                int32_t mg = cal.scale != 0.0f ? counts_to_mg(last_filt) : 0;
                uint8_t st = 1u | (cal.scale != 0.0f ? 2u : 0u) | (fast_mode ? 8u : 0u);
                i2c_publish(mg, last_filt, raw, st, (uint8_t)n_samples);

                if (stream_on) {
                    uart_int((int32_t)g_ms); uart_putc(',');
                    uart_int(raw); uart_putc(',');
                    uart_int(last_med); uart_putc(',');
                    uart_int(last_filt); uart_putc(',');
                    uart_milli(mg); uart_puts("\r\n");
                }
                pin_hi(GPIOB, PIN_LED); led_off_at = g_ms + 20;   /* blink per sample */
            }
        }

        /* --- ADC watchdog: restart it if no data for 1 s --- */
        if ((g_ms - last_sample_ms) > 1000) {
            if (!adc_fault) uart_puts("# ADC timeout, restarting\r\n");
            adc_fault = true;
            i2c_publish(0, last_filt, last_raw, 4u, (uint8_t)n_samples);
            (void)ads_start();
            filter_reset(); settle = 1;
            last_sample_ms = g_ms;
        }

        /* --- LED --- */
        if (adc_fault) { if ((g_ms / 100) & 1) pin_hi(GPIOB, PIN_LED); else pin_lo(GPIOB, PIN_LED); }
        else if ((int32_t)(g_ms - led_off_at) >= 0) pin_lo(GPIOB, PIN_LED);

        /* --- UART line input --- */
        while (rx_tail != rx_head) {
            char ch = (char)rx_buf[rx_tail]; rx_tail = (uint8_t)((rx_tail + 1) % sizeof rx_buf);
            if (ch == '\r' || ch == '\n') { line[llen] = 0; if (llen) command(line); llen = 0; }
            else if (llen < sizeof line - 1) line[llen++] = ch;
        }

        /* --- I2C commands --- */
        uint8_t ic = i2c_cmd;
        if (ic) {
            i2c_cmd = 0;
            if (ic == 1) do_tare(); else if (ic == 2) do_selfcal(); else if (ic == 3) do_save();
        }
    }
}
