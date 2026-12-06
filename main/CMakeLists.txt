idf_component_register(SRCS "main.c" "usb_pad.c" "net_dsu.c" "status_led.c" "netctl.c"
                       INCLUDE_DIRS "."
                       REQUIRES ns2pad_core esp_timer esp_wifi esp_netif esp_event nvs_flash esp_driver_gpio lwip)
