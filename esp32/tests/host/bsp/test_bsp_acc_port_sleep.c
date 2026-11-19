#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "bsp_acc_port.h"
#include "boards/board_select.h"
#include "driver/uart.h"
#include "esp_pm.h"
#define CHECK(x) do {if(!(x)){fprintf(stderr,"FAIL %d: %s\n",__LINE__,#x);exit(1);}}while(0)
static bool high,irq_enabled,wakeup_enabled,high_on_arm,tx_busy,tx_low;
static unsigned held,created,uart_reads,callbacks;
static int lock_token,irq_type;
static const char *failure;
static void (*isr)(void *);
static void *isr_arg;
static esp_err_t result(const char *name){if(failure && !strcmp(failure,name)){failure=NULL;return ESP_FAIL;}return ESP_OK;}
esp_err_t esp_pm_lock_create(esp_pm_lock_type_t type,int arg,const char *name,esp_pm_lock_handle_t *out){CHECK(type==ESP_PM_NO_LIGHT_SLEEP && arg==0 && name);esp_err_t e=result("create");if(e==ESP_OK){created++;*out=&lock_token;}return e;}
esp_err_t esp_pm_lock_acquire(esp_pm_lock_handle_t h){CHECK(h==&lock_token);esp_err_t e=result("acquire");if(e==ESP_OK){CHECK(held==0);held++;}return e;}
esp_err_t esp_pm_lock_release(esp_pm_lock_handle_t h){CHECK(h==&lock_token && held==1);esp_err_t e=result("release");if(e==ESP_OK)held--;return e;}
esp_err_t esp_pm_lock_delete(esp_pm_lock_handle_t h){CHECK(h==&lock_token && !held);created--;return ESP_OK;}
esp_err_t uart_driver_install(int port,int rx,int tx,int events,void *queue,int flags){CHECK(port==BOARD_ACC_UART_NUM && rx>=66 && tx==0);(void)events;(void)queue;(void)flags;return result("uart");}
esp_err_t uart_driver_delete(int port){CHECK(port==BOARD_ACC_UART_NUM);return ESP_OK;}
esp_err_t uart_param_config(int port,const uart_config_t *c){CHECK(port==BOARD_ACC_UART_NUM && c->baud_rate==115200);return ESP_OK;}
esp_err_t uart_set_pin(int port,int tx,int rx,int rts,int cts){CHECK(port==BOARD_ACC_UART_NUM && tx==BOARD_ACC_TX && rx==BOARD_ACC_RX);(void)rts;(void)cts;return ESP_OK;}
esp_err_t uart_set_rx_timeout(int port,unsigned symbols){CHECK(port==BOARD_ACC_UART_NUM && symbols==2);return ESP_OK;}
esp_err_t uart_flush_input(int port){CHECK(port==BOARD_ACC_UART_NUM);return ESP_OK;}
int uart_read_bytes(int port,void *buf,size_t len,TickType_t t){CHECK(port==BOARD_ACC_UART_NUM && held==1);(void)buf;(void)len;(void)t;uart_reads++;return 0;}
esp_err_t uart_get_buffered_data_len(int port,size_t *n){CHECK(port==BOARD_ACC_UART_NUM);*n=0;return ESP_OK;}
esp_err_t uart_wait_tx_done(int port,uint32_t ticks)
{
    CHECK(port==BOARD_ACC_UART_NUM && ticks>0 && held==1);
    esp_err_t err=result("drain");
    if (err==ESP_OK) tx_busy=false;
    return err;
}
esp_err_t uart_set_line_inverse(int port,uint32_t mask)
{
    CHECK(port==BOARD_ACC_UART_NUM && (mask==UART_SIGNAL_TXD_INV || mask==UART_SIGNAL_INV_DISABLE));
    if (mask==UART_SIGNAL_TXD_INV) CHECK(held==1 && !tx_busy);
    tx_low=mask==UART_SIGNAL_TXD_INV;
    return ESP_OK;
}
int uart_write_bytes(int port,const void *buf,size_t n)
{
    CHECK(port==BOARD_ACC_UART_NUM && held==1 && !tx_low);
    (void)buf;
    tx_busy=n>0;
    return (int)n;
}
esp_err_t gpio_set_pull_mode(gpio_num_t pin,int mode){CHECK(pin==BOARD_ACC_RX && mode==GPIO_PULLDOWN_ONLY);return ESP_OK;}
esp_err_t gpio_set_intr_type(gpio_num_t pin,int type){CHECK(pin==BOARD_ACC_RX && (type==GPIO_INTR_DISABLE || type==GPIO_INTR_HIGH_LEVEL || type==GPIO_INTR_POSEDGE));irq_type=type;return ESP_OK;}
int gpio_get_level(gpio_num_t pin){CHECK(pin==BOARD_ACC_RX);return high;}
esp_err_t gpio_wakeup_enable(gpio_num_t pin,int type){CHECK(pin==BOARD_ACC_RX && type==GPIO_INTR_HIGH_LEVEL && held==1);esp_err_t e=result("wake");if(e==ESP_OK){wakeup_enabled=true;irq_type=type;}return e;}
esp_err_t gpio_wakeup_disable(gpio_num_t pin){CHECK(pin==BOARD_ACC_RX && held==1);esp_err_t e=result("unwake");if(e==ESP_OK)wakeup_enabled=false;return e;}
static void fire(void){if(irq_enabled && high && irq_type==GPIO_INTR_HIGH_LEVEL){CHECK(isr);isr(isr_arg);CHECK(!irq_enabled);}}
esp_err_t gpio_intr_enable(gpio_num_t pin){CHECK(pin==BOARD_ACC_RX);esp_err_t e=result("arm");if(e!=ESP_OK)return e;CHECK(wakeup_enabled && held==1);irq_enabled=true;if(high_on_arm){high_on_arm=false;high=true;}fire();return ESP_OK;}
esp_err_t gpio_intr_disable(gpio_num_t pin){CHECK(pin==BOARD_ACC_RX);esp_err_t e=result("disable");if(e==ESP_OK)irq_enabled=false;return e;}
esp_err_t bsp_priv_gpio_isr_init(void){return result("isr");}
esp_err_t gpio_isr_handler_add(gpio_num_t pin,void (*fn)(void *),void *arg){CHECK(pin==BOARD_ACC_RX);esp_err_t e=result("handler");if(e==ESP_OK){isr=fn;isr_arg=arg;irq_enabled=true;fire();}return e;}
static void on_rise(void *arg){CHECK(arg==&lock_token && !irq_enabled);callbacks++;}
int main(int argc,char **argv){
 CHECK(argc==2);
 const char *mode=argv[1];
 if(!strcmp(mode,"startup_high")){
  high=true;CHECK(bsp_acc_port_init(115200,on_rise,&lock_token)==ESP_OK);
  CHECK(callbacks==0 && !irq_enabled && irq_type==GPIO_INTR_DISABLE && held==1);
  CHECK(bsp_acc_port_watch(true)==ESP_OK);CHECK(callbacks==1 && !irq_enabled && wakeup_enabled && held==1);
  high=false;CHECK(bsp_acc_port_watch(true)==ESP_OK && !held && irq_enabled);return 0;
 }
 if(!strncmp(mode,"init_",5)){
  failure=mode+5;CHECK(bsp_acc_port_init(115200,on_rise,&lock_token)==ESP_FAIL);CHECK(!held && !created);
  CHECK(bsp_acc_port_init(115200,on_rise,&lock_token)==ESP_OK);CHECK(held==1 && created==1);return 0;
 }
 CHECK(bsp_acc_port_init(115200,on_rise,&lock_token)==ESP_OK);CHECK(held==1 && created==1);
 CHECK(bsp_acc_port_watch(true)==ESP_OK);CHECK(!held && irq_enabled && wakeup_enabled);
 if(!strcmp(mode,"lifecycle")){
  CHECK(bsp_acc_port_watch(true)==ESP_OK && !held);
  CHECK(bsp_acc_port_watch(false)==ESP_OK && held==1 && !irq_enabled && !wakeup_enabled);
  CHECK(bsp_acc_port_watch(false)==ESP_OK && held==1);
  uint8_t byte=0;CHECK(bsp_acc_port_read(&byte,1,10)==0 && uart_reads==1);CHECK(bsp_acc_port_write(&byte,1)==ESP_OK);
  high=true;CHECK(bsp_acc_port_watch(true)==ESP_OK && held==1 && wakeup_enabled && !irq_enabled && callbacks==1);
  fire();CHECK(callbacks==1);high=false;CHECK(bsp_acc_port_watch(true)==ESP_OK && !held && irq_enabled);
 }else if(!strcmp(mode,"hwtest_tx_hold")){
  uint8_t byte=0;
  CHECK(bsp_acc_port_tx_hold_low(true)==ESP_ERR_INVALID_STATE);
  CHECK(bsp_acc_port_watch(false)==ESP_OK && held==1);
  CHECK(bsp_acc_port_write(&byte,1)==ESP_OK && tx_busy);
  CHECK(bsp_acc_port_tx_hold_low(true)==ESP_OK && tx_low && !tx_busy);
  CHECK(bsp_acc_port_write(&byte,1)==ESP_ERR_INVALID_STATE);
  CHECK(bsp_acc_port_watch(true)==ESP_ERR_INVALID_STATE && held==1);
  CHECK(bsp_acc_port_tx_hold_low(false)==ESP_OK && !tx_low);
  CHECK(bsp_acc_port_write(&byte,1)==ESP_OK && tx_busy);
 }else if(!strcmp(mode,"hwtest_tx_drain_failure")){
  uint8_t byte=0;
  CHECK(bsp_acc_port_watch(false)==ESP_OK);
  CHECK(bsp_acc_port_write(&byte,1)==ESP_OK && tx_busy);
  failure="drain";
  CHECK(bsp_acc_port_tx_hold_low(true)==ESP_FAIL && !tx_low && tx_busy);
  CHECK(bsp_acc_port_tx_hold_low(true)==ESP_OK && tx_low && !tx_busy);
  CHECK(bsp_acc_port_tx_hold_low(false)==ESP_OK && !tx_low);
  CHECK(bsp_acc_port_watch(true)==ESP_OK && !held && irq_enabled);
 }else if(!strcmp(mode,"insert_on_arm")){
  high_on_arm=true;CHECK(bsp_acc_port_watch(true)==ESP_OK);CHECK(held==1 && callbacks==1 && !irq_enabled && wakeup_enabled);
  high=false;CHECK(bsp_acc_port_watch(true)==ESP_OK && !held && irq_enabled);
  high=true;fire();CHECK(callbacks==2 && !irq_enabled);high=false;CHECK(bsp_acc_port_watch(true)==ESP_OK && !held && irq_enabled);
 }else if(!strcmp(mode,"acquire_failure")){
  failure="acquire";CHECK(bsp_acc_port_watch(false)==ESP_FAIL);CHECK(!held && wakeup_enabled);
  CHECK(bsp_acc_port_watch(false)==ESP_OK && held==1 && !wakeup_enabled);
 }else{
  CHECK(bsp_acc_port_watch(false)==ESP_OK && held==1);
  failure=mode;CHECK(bsp_acc_port_watch(!strcmp(mode,"unwake")?false:true)==ESP_FAIL);CHECK(held==1);
  CHECK(bsp_acc_port_watch(true)==ESP_OK && !held && irq_enabled && wakeup_enabled);
 }
 puts("pogo UART sleep protection passed");return 0;
}
