// Host unit test of board_pins_check(), built and run by tools/test/board_pins_test.sh
#undef NDEBUG
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef int gpio_num_t;
#define GPIO_NUM_NC (-1)
#define SOC_EMAC_SUPPORTED 1
#include "types.inc"

static int board_psram_clash(const ThisConfigStruct *c) { (void)c; return -1; }
#include "check.inc"

static void set_uart(UartConfig *u, int first)   // first < 0: no pins, else six pins in a row
{
    gpio_num_t *p[] = {&u->txPin, &u->rxPin, &u->rstPin, &u->bslPin, &u->rtsPin, &u->ctsPin};
    for (int i = 0; i < 6; i++) *p[i] = first < 0 ? GPIO_NUM_NC : first + i;
}

static ThisConfigStruct empty(void)
{
    ThisConfigStruct c;
    memset(&c, 0, sizeof(c));
    c.eth.phyType = ETH_PHY_NONE;
    c.eth.pwrPin = c.eth.mdcPin = c.eth.mdiPin = GPIO_NUM_NC;
    c.eth.sclkPin = c.eth.mosiPin = c.eth.misoPin = c.eth.csPin = c.eth.intPin = GPIO_NUM_NC;
    c.mist.btnPin = c.mist.uartSelPin = c.mist.ledModePin = c.mist.ledPwrPin = c.mist.oneWirePin = GPIO_NUM_NC;
    set_uart(&c.uart1, -1);
    set_uart(&c.uart2, -1);
    return c;
}

// Everything assigned and nothing shared: 27 pins. The numbers only have to differ, the check does not judge them
static ThisConfigStruct full(void)
{
    ThisConfigStruct c = empty();
    c.eth.phyType = ETH_PHY_LAN8720;
    c.eth.clkMode = ETH_CLOCK_GPIO17_OUT;
    c.eth.mdcPin = 23; c.eth.mdiPin = 18; c.eth.pwrPin = 12;
    c.mist.btnPin = 1; c.mist.uartSelPin = 2; c.mist.ledModePin = 3; c.mist.ledPwrPin = 4; c.mist.oneWirePin = 5;
    set_uart(&c.uart1, 40);
    set_uart(&c.uart2, 50);
    return c;
}

static bool says(const ThisConfigStruct *c, const char *want)
{
    const char *got = board_pins_check(c);
    if (got && !strcmp(got, want)) return true;
    printf("got \"%s\", want \"%s\"\n", got ? got : "(ok)", want);
    return false;
}

int main(void)
{
    ThisConfigStruct c = full();
#ifdef SMALL_TABLE
    assert(says(&c, "Pin check: too many pins"));
    puts("board_pins_test (table too small): all passed");
#else
    assert(!board_pins_check(&c));
    // the very last pin is still checked, against the first, a middle and the last entry of the table
    c.uart2.ctsPin = 23;
    assert(says(&c, "UART2 CTS: GPIO 23 is used by Ethernet MDC"));
    c.uart2.ctsPin = 5;
    assert(says(&c, "UART2 CTS: GPIO 5 is used by 1-Wire"));
    c.uart2.ctsPin = c.uart2.rtsPin;
    assert(says(&c, "UART2 CTS: GPIO 54 is used by UART2"));

    c = empty();
    assert(!board_pins_check(&c));
    set_uart(&c.uart1, 12);
    assert(!board_pins_check(&c));
    c.eth.phyType = ETH_PHY_LAN8720;   // T-ETH-Lite: PHY power on GPIO12
    c.eth.pwrPin = 12;
    assert(says(&c, "UART1 TX: GPIO 12 is used by Ethernet PHY power/reset"));
    c = empty();
    c.eth.phyType = ETH_PHY_W5500;
    c.eth.csPin = 9;
    c.uart2.rxPin = 9;
    assert(says(&c, "UART2 RX: GPIO 9 is used by Ethernet CS"));
    puts("board_pins_test: all passed");
#endif
    return 0;
}
