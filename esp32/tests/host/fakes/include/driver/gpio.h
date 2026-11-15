#pragma once
#include <stdint.h>
#include "esp_err.h"
typedef int gpio_num_t;
enum {GPIO_NUM_NC=-1, GPIO_NUM_0=0,GPIO_NUM_1=1,GPIO_NUM_2=2,GPIO_NUM_3=3,GPIO_NUM_4=4,GPIO_NUM_5=5,GPIO_NUM_6=6,GPIO_NUM_7=7,GPIO_NUM_8=8,GPIO_NUM_9=9,GPIO_NUM_10=10,GPIO_NUM_11=11,GPIO_NUM_12=12,GPIO_NUM_13=13,GPIO_NUM_14=14,GPIO_NUM_15=15,GPIO_NUM_16=16,GPIO_NUM_17=17,GPIO_NUM_18=18,GPIO_NUM_19=19,GPIO_NUM_20=20,GPIO_NUM_21=21,GPIO_NUM_22=22,GPIO_NUM_23=23,GPIO_NUM_24=24,GPIO_NUM_25=25,GPIO_NUM_26=26,GPIO_NUM_27=27,GPIO_NUM_28=28,GPIO_NUM_29=29,GPIO_NUM_30=30,GPIO_NUM_31=31,GPIO_NUM_32=32,GPIO_NUM_33=33,GPIO_NUM_34=34,GPIO_NUM_35=35,GPIO_NUM_36=36,GPIO_NUM_37=37,GPIO_NUM_38=38,GPIO_NUM_39=39,GPIO_NUM_40=40,GPIO_NUM_41=41,GPIO_NUM_42=42,GPIO_NUM_43=43,GPIO_NUM_44=44,GPIO_NUM_45=45,GPIO_NUM_46=46,GPIO_NUM_47=47,GPIO_NUM_48=48,GPIO_NUM_61=61};
#define GPIO_MODE_OUTPUT 1
#define GPIO_MODE_INPUT 2
typedef int gpio_pullup_t;
typedef int gpio_pulldown_t;
#define GPIO_PULLUP_ENABLE 1
#define GPIO_PULLDOWN_ENABLE 1
#define GPIO_INTR_ANYEDGE 3
#define GPIO_INTR_LOW_LEVEL 4
#define GPIO_INTR_HIGH_LEVEL 5
#define GPIO_PULLUP_DISABLE 0
#define GPIO_PULLDOWN_DISABLE 0
#define GPIO_INTR_DISABLE 0
typedef struct {uint64_t pin_bit_mask;int mode,pull_up_en,pull_down_en,intr_type;} gpio_config_t;
esp_err_t gpio_config(const gpio_config_t *);
esp_err_t gpio_set_level(gpio_num_t,int);

int gpio_get_level(gpio_num_t);
esp_err_t gpio_set_intr_type(gpio_num_t,int);
esp_err_t gpio_intr_enable(gpio_num_t);
esp_err_t gpio_intr_disable(gpio_num_t);
esp_err_t gpio_isr_handler_add(gpio_num_t,void (*)(void *),void *);
esp_err_t gpio_isr_handler_remove(gpio_num_t);

esp_err_t gpio_wakeup_enable(gpio_num_t,int);
esp_err_t gpio_wakeup_disable(gpio_num_t);

#define GPIO_INTR_POSEDGE 1
#define GPIO_PULLDOWN_ONLY 2
esp_err_t gpio_set_pull_mode(gpio_num_t,int);
