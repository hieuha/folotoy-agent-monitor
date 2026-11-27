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

# Vietnamese glyph subsets; regenerate with tools/gen-agent-monitor-fonts.sh.
target_sources(${COMPONENT_LIB} PRIVATE
    "${CMAKE_CURRENT_LIST_DIR}/../assets/fonts/agent_font_vi_12.c"
    "${CMAKE_CURRENT_LIST_DIR}/../assets/fonts/agent_font_vi_14.c"
    "${CMAKE_CURRENT_LIST_DIR}/../assets/fonts/agent_font_vi_20.c"
)
