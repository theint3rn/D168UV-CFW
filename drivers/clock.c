/* Clocks as the stock firmware sets them (FUN_0801a864): HEXT 12 MHz -> PLL x10 = 120 MHz SCLK = HCLK,
 * APB1 = APB2 = 60 MHz (timers 120 MHz), ADC clock PCLK2/4 = 15 MHz. PLLMULT low field 8 = x10, PLLRANGE set
 * (> 72 MHz), switch through the auto-step mode (CRM_MISC2 [5:4], stock FUN_080a0138). */
#include "at32f403a.h"
#include "hal.h"

static bool wait_bit(uint32_t addr, uint32_t mask, bool set)
{
    for(uint32_t n = 0; n < 1000000u; n++) { if(((REG32(addr) & mask) != 0) == set) { return true; } }
    return false;
}

static bool wait_sclk(uint32_t sel)
{
    for(uint32_t n = 0; n < 1000000u; n++) { if(((CRM_CFG >> 2) & 3u) == sel) { return true; } }
    return false;
}

static void sclk_select(uint32_t sel)                           /* through the auto-step mode, as stock */
{
    CRM_MISC2 |= 3u << 4;
    CRM_CFG = (CRM_CFG & ~3u) | sel;
    wait_sclk(sel);
    CRM_MISC2 &= ~(3u << 4);
}

/* Pre-flash audit F4 / F9: the bootloader may hand over with the PLL running as SCLK, so SCLK goes to HICK (8 MHz)
 * first (the PLL must not be reconfigured while it is the system clock), then PLL off -> configured -> on -> SCLK.
 * If HEXT or the PLL does not come up, SCLK stays on HICK, g_clk_err = 1: the UI shows "CLK ERR" and TX is refused
 * (hal/safety.c); SysTick-based times then run 15x slow, UART baud rates are wrong. */
void clock_init(void)
{
    g_clk_err = 0;
    CRM_CTRL |= 1u << 0;                                        /* HICKEN */
    wait_bit((uint32_t)&CRM_CTRL, 1u << 1, true);               /* HICKSTBL */
    if(((CRM_CFG >> 2) & 3u) != 0u) { sclk_select(0u); }       /* SCLK = HICK */
    CRM_CTRL &= ~(1u << 24);                                    /* PLL off while configuring */
    bool ok = wait_bit((uint32_t)&CRM_CTRL, 1u << 25, false);

    CRM_CTRL |= 1u << 16;                                       /* HEXTEN */
    ok = ok && wait_bit((uint32_t)&CRM_CTRL, 1u << 17, true);   /* HEXTSTBL */
    uint32_t cfg = CRM_CFG;
    cfg &= ~((0xFu << 4) | (7u << 8) | (7u << 11) | (3u << 14) | (1u << 16) | (1u << 17) | (0xFu << 18) |
             (1u << 28) | (3u << 29) | (1u << 31));
    /* APB1 = APB2 = 60 MHz at any CFW_HCLK: /2 at 120 MHz (stock), /4 at 240 MHz (APBxDIV 4 = /2, 5 = /4) */
    uint32_t apb = CFW_HCLK == 240000000u ? 5u : 4u;
    cfg |= (apb << 8) | (apb << 11);                            /* APB1, APB2, AHB /1 */
    cfg |= 1u << 14;                                            /* ADC /4 (of PCLK2 60 MHz = 15 MHz) */
    /* PLL multiplier m = HCLK / 12 MHz, 6-bit code {PLLMULT_H [30:29], PLLMULT_L [21:18]} (RM 4.3.2): m - 2 up to x15
     * (x10 = 8, stock), x16 = 14/15, m - 1 from x17 (x20 = 0b010011 -> L 3, H 1) */
    const uint32_t m = CFW_HCLK / 12000000u;
    const uint32_t mf = m <= 15u ? m - 2u : m - 1u;
    if(ok) { cfg |= (1u << 16) | ((mf & 0xFu) << 18) | ((mf >> 4) << 29) | (1u << 31); }   /* HEXT, x m, range > 72 MHz */
    CRM_CFG = cfg;
    if(ok) {
        CRM_CTRL |= 1u << 24;                                   /* PLLEN */
        ok = wait_bit((uint32_t)&CRM_CTRL, 1u << 25, true);     /* PLLSTBL */
    }
    if(ok) {
        sclk_select(2u);                                        /* SCLK = PLL */
        ok = ((CRM_CFG >> 2) & 3u) == 2u;
        if(!ok) { sclk_select(0u); }
    }
    if(!ok) { g_clk_err = 1; }
}
