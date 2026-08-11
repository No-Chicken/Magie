# Profile-scoped dependency carrier: its manifest fetches the official CST816S
# registry component, and this public edge exposes it to the V1 BSP consumer.
idf_component_register(REQUIRES esp_lcd_touch_cst816s)
