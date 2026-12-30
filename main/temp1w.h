#ifndef TEMP1W_H
#define TEMP1W_H
#include "driver/gpio.h"
void temp1w_start(gpio_num_t pin);
#include <stdbool.h>
bool temp1w_get(float *c); // last DS18B20 reading (every 10 s); false = no sensor
#endif
