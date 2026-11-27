idf_component_register(
    SRCS "main.c"
         "agent_proto.c"
         "agent_model.c"
         "agent_ble.c"
         "agent_sound.c"
         "agent_ui.c"
    INCLUDE_DIRS "."
    REQUIRES bsp bt esp_hw_support esp_timer nvs_flash
)
