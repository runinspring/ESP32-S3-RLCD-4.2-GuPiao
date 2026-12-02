idf_component_register(
    SRCS "user_app.cpp"
    INCLUDE_DIRS "./"
    REQUIRES
    port_bsp
    app_bsp
    ui_bsp
    lvgl
    esp_wifi
    esp_event
    esp_netif
    esp_timer
    nvs_flash
    lwip
)
