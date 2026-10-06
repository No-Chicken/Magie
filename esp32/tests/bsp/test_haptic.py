"""Exercise the real PWM driver with deterministic timer/LEDC substitutes."""
import argparse
from pathlib import Path
import subprocess

p=argparse.ArgumentParser();p.add_argument('--output',required=True,type=Path);args=p.parse_args()
out=args.output.resolve();out.mkdir(parents=True,exist_ok=True)
bsp=Path(__file__).resolve().parents[2]/'components/bsp_eebadge'
mocks={
'esp_err.h':'''#pragma once
typedef int esp_err_t;
#define ESP_OK 0
#define ESP_ERR_NOT_SUPPORTED 1
#define ESP_ERR_INVALID_ARG 2
#define ESP_ERR_INVALID_STATE 3
''',
'boards/board_select.h':'#define BOARD_HAS_HAPTIC 1\n#define BOARD_HAPTIC_GPIO 45\n',
'sys/lock.h':'typedef int _lock_t;\nstatic void _lock_acquire(_lock_t *p){(void)p;}\nstatic void _lock_release(_lock_t *p){(void)p;}\n',
'driver/ledc.h':'''#pragma once
#include <stdint.h>
#include "esp_err.h"
enum {LEDC_LOW_SPEED_MODE,LEDC_CHANNEL_0,LEDC_TIMER_0,LEDC_TIMER_10_BIT,LEDC_AUTO_CLK};
typedef struct {int speed_mode,timer_num,duty_resolution,freq_hz,clk_cfg;} ledc_timer_config_t;
typedef struct {int gpio_num,speed_mode,channel,timer_sel;uint32_t duty;} ledc_channel_config_t;
esp_err_t ledc_timer_config(const ledc_timer_config_t *);
esp_err_t ledc_channel_config(const ledc_channel_config_t *);
esp_err_t ledc_set_duty(int,int,uint32_t);
esp_err_t ledc_update_duty(int,int);
''',
'esp_timer.h':'''#pragma once
#include <stdint.h>
#include "esp_err.h"
typedef void *esp_timer_handle_t;
typedef struct {void (*callback)(void *);void *arg;const char *name;} esp_timer_create_args_t;
esp_err_t esp_timer_create(const esp_timer_create_args_t *,esp_timer_handle_t *);
esp_err_t esp_timer_stop(esp_timer_handle_t);
esp_err_t esp_timer_start_once(esp_timer_handle_t,uint64_t);
int64_t esp_timer_get_time(void);
''',
'test.c':'''#include <assert.h>
#include <stdio.h>
#include "bsp_haptic.h"
#include "driver/ledc.h"
#include "esp_timer.h"
static esp_timer_create_args_t timer;static int64_t now;
static unsigned creates,duty;static int fail_timer,fail_pwm;
esp_err_t ledc_timer_config(const ledc_timer_config_t *c){assert(c->freq_hz==20000);return 0;}
esp_err_t ledc_channel_config(const ledc_channel_config_t *c){assert(c->gpio_num==45&&c->duty==0);duty=c->duty;return 0;}
esp_err_t ledc_set_duty(int a,int b,uint32_t d){(void)a;(void)b;if(d&&fail_pwm)return 3;duty=d;return 0;}
esp_err_t ledc_update_duty(int a,int b){(void)a;(void)b;return 0;}
esp_err_t esp_timer_create(const esp_timer_create_args_t *a,esp_timer_handle_t *h){timer=*a;creates++;*h=&timer;return 0;}
esp_err_t esp_timer_stop(esp_timer_handle_t h){(void)h;return 0;}
esp_err_t esp_timer_start_once(esp_timer_handle_t h,uint64_t us){(void)h;assert(us<=2000000);return fail_timer?3:0;}
int64_t esp_timer_get_time(void){return now;}
int main(void){
 assert(bsp_haptic_pulse(50,100)==ESP_ERR_INVALID_STATE);
 assert(bsp_haptic_init()==0&&duty==0&&creates==1);
 assert(bsp_haptic_init()==0&&creates==1);
 assert(bsp_haptic_pulse(0,100)==ESP_ERR_INVALID_ARG);
 assert(bsp_haptic_pulse(101,100)==ESP_ERR_INVALID_ARG);
 assert(bsp_haptic_pulse(50,0)==ESP_ERR_INVALID_ARG);
 assert(bsp_haptic_pulse(50,2001)==ESP_ERR_INVALID_ARG);
 assert(bsp_haptic_pulse(100,100)==0&&duty==1023);
 now=90000;assert(bsp_haptic_pulse(50,200)==0&&duty==511);
 now=100000;timer.callback(timer.arg);assert(duty==511);
 now=290000;timer.callback(timer.arg);assert(duty==0);
 assert(bsp_haptic_pulse(50,2000)==0&&duty==511);
 assert(bsp_haptic_stop()==0&&duty==0);timer.callback(timer.arg);assert(duty==0);
 fail_timer=1;assert(bsp_haptic_pulse(50,100)==3&&duty==0);fail_timer=0;
 fail_pwm=1;assert(bsp_haptic_pulse(50,100)==3&&duty==0);
 puts("haptic: startup off, bounds, replacement deadline, timed stop and failure cleanup passed");return 0;
}
'''}
for name,text in mocks.items():
    path=out/name;path.parent.mkdir(parents=True,exist_ok=True);path.write_text(text,encoding='utf-8')
exe=out/'test-haptic.exe'
# Preserve production bytes while resolving its private board include to mocks.
staged=out/'bsp_haptic.c';staged.write_bytes((bsp/'bsp_haptic.c').read_bytes())
subprocess.run(['cl','/nologo','/utf-8','/W4','/WX','/I'+str(out),'/I'+str(bsp/'include'),
                str(staged),str(out/'test.c'),'/Fe:'+str(exe)],cwd=out,check=True)
subprocess.run([str(exe)],check=True)
