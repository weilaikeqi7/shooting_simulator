set(srcs
    "main.c"
    "color_test.c"
    "remote_hid.c"
    "shooting_app.c"
    "calibration_score.c"
    "assets_init.c"
    "reveal_flow.c"
    "reveal_view.c"
    "motion_flow.c"
    "motion_score.c"
    "motion_view.c"
    "esp_timer_stop_blocking_compat.c"
    "esp_hid_gap.c"
)
if(APP_ENABLE_DEVICE_VERIFY)
    list(APPEND srcs "device_verify.c")
endif()
set(include_dirs ".")

set(mmap_asset_sources
    "chest_target.png"
    "front_sight.png"
    "MiSans/ttf/MiSans-Regular.ttf"
    "reveal_head_placeholder.png"
    "reveal_half_placeholder.png"
    "motion_runner_placeholder.png"
    "reveal_portrait_placeholder.png"
)
# A changed manifest selects a fresh staging directory, so renamed or removed
# files cannot remain in the next resource image.
string(SHA256 mmap_asset_manifest_hash "${mmap_asset_sources}")
string(SUBSTRING "${mmap_asset_manifest_hash}" 0 12 mmap_asset_manifest_hash)
set(mmap_asset_build_dir "${CMAKE_CURRENT_BINARY_DIR}/asset_stage_${mmap_asset_manifest_hash}/mmap_assets")
set(mmap_asset_files)

# Keep the RGB partial draw buffer in PSRAM. esp_lvgl_adapter v0.5.0
# allocates this buffer in internal RAM even when the display profile uses PSRAM.
set(esp_lvgl_adapter_display_manager
    "${PROJECT_DIR}/managed_components/espressif__esp_lvgl_adapter/src/display/display_manager.c")
if(EXISTS "${esp_lvgl_adapter_display_manager}")
    file(READ "${esp_lvgl_adapter_display_manager}" adapter_display_manager_src)
    string(REPLACE "\r\n" "\n" adapter_display_manager_src "${adapter_display_manager_src}")
    string(REPLACE
        "void *buf = display_manager_alloc_draw_buffer(cfg->draw_buf_pixels * color_size, false);"
        "void *buf = display_manager_alloc_draw_buffer(cfg->draw_buf_pixels * color_size, profile->use_psram);"
        adapter_display_manager_patched
        "${adapter_display_manager_src}"
    )
    # Runtime rotation for function 5's vertical 480x800 mode. The managed
    # component is ignored by git, so apply the tracked snippet idempotently.
    set(adapter_rotation_patch "${CMAKE_CURRENT_LIST_DIR}/../patches/esp_lvgl_adapter_0.5.0/display_manager_set_rotation.c.inc")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${adapter_rotation_patch}")
    string(FIND "${adapter_display_manager_patched}" "\nesp_err_t display_manager_set_rotation(" adapter_rotation_pos)
    if(NOT adapter_rotation_pos EQUAL -1)
        string(SUBSTRING "${adapter_display_manager_patched}" 0 ${adapter_rotation_pos} adapter_display_manager_patched)
    endif()
    file(READ "${adapter_rotation_patch}" adapter_rotation_impl)
    string(REPLACE "\r\n" "\n" adapter_rotation_impl "${adapter_rotation_impl}")
    string(APPEND adapter_display_manager_patched "\n${adapter_rotation_impl}")
    if(NOT adapter_display_manager_patched STREQUAL adapter_display_manager_src)
        file(WRITE "${esp_lvgl_adapter_display_manager}" "${adapter_display_manager_patched}")
    endif()
endif()

set(esp_lvgl_adapter_dir "${PROJECT_DIR}/managed_components/espressif__esp_lvgl_adapter")

# Runtime rotation API: internal declaration, public declaration and wrapper.
set(esp_lvgl_adapter_display_manager_header "${esp_lvgl_adapter_dir}/src/display/display_manager.h")
if(EXISTS "${esp_lvgl_adapter_display_manager_header}")
    file(READ "${esp_lvgl_adapter_display_manager_header}" adapter_display_manager_header_src)
    string(REPLACE "\r\n" "\n" adapter_display_manager_header_src "${adapter_display_manager_header_src}")
    string(FIND "${adapter_display_manager_header_src}" "display_manager_set_rotation(" adapter_rotation_decl_pos)
    if(adapter_rotation_decl_pos EQUAL -1)
        string(REPLACE
            "/**\n * @brief Get display node by LVGL display handle"
            "esp_err_t display_manager_set_rotation(lv_display_t *disp,\n                                       esp_lv_adapter_rotation_t rotation);\n\n/**\n * @brief Get display node by LVGL display handle"
            adapter_display_manager_header_patched
            "${adapter_display_manager_header_src}"
        )
        if(NOT adapter_display_manager_header_patched STREQUAL adapter_display_manager_header_src)
            file(WRITE "${esp_lvgl_adapter_display_manager_header}" "${adapter_display_manager_header_patched}")
        endif()
    endif()
endif()

set(esp_lvgl_adapter_display_header "${esp_lvgl_adapter_dir}/include/esp_lv_adapter_display.h")
if(EXISTS "${esp_lvgl_adapter_display_header}")
    file(READ "${esp_lvgl_adapter_display_header}" adapter_display_header_src)
    string(REPLACE "\r\n" "\n" adapter_display_header_src "${adapter_display_header_src}")
    string(FIND "${adapter_display_header_src}" "esp_lv_adapter_set_rotation(" adapter_public_rotation_pos)
    if(adapter_public_rotation_pos EQUAL -1)
        string(REPLACE
            "uint8_t esp_lv_adapter_get_required_frame_buffer_count(esp_lv_adapter_tear_avoid_mode_t tear_avoid_mode,\n                                                       esp_lv_adapter_rotation_t rotation);"
            "uint8_t esp_lv_adapter_get_required_frame_buffer_count(esp_lv_adapter_tear_avoid_mode_t tear_avoid_mode,\n                                                       esp_lv_adapter_rotation_t rotation);\n\n/**\n * @brief Change display rotation at runtime\n *\n * Only direct-mode displays backed by RGB panel frame buffers are supported.\n * The logical LVGL resolution, rotated flush path and panel output buffers are\n * all updated together. Call it from the LVGL context.\n */\nesp_err_t esp_lv_adapter_set_rotation(lv_display_t *disp,\n                                      esp_lv_adapter_rotation_t rotation);"
            adapter_display_header_patched
            "${adapter_display_header_src}"
        )
        if(NOT adapter_display_header_patched STREQUAL adapter_display_header_src)
            file(WRITE "${esp_lvgl_adapter_display_header}" "${adapter_display_header_patched}")
        endif()
    endif()
endif()

set(esp_lvgl_adapter_core "${esp_lvgl_adapter_dir}/src/adapter/esp_lv_adapter.c")
if(EXISTS "${esp_lvgl_adapter_core}")
    file(READ "${esp_lvgl_adapter_core}" adapter_core_src)
    string(REPLACE "\r\n" "\n" adapter_core_src "${adapter_core_src}")
    string(FIND "${adapter_core_src}" "esp_lv_adapter_set_rotation(" adapter_core_rotation_pos)
    if(adapter_core_rotation_pos EQUAL -1)
        string(REPLACE
            "lv_display_t *esp_lv_adapter_register_display(const esp_lv_adapter_display_config_t *config)\n{"
            "esp_err_t esp_lv_adapter_set_rotation(lv_display_t *disp,\n                                      esp_lv_adapter_rotation_t rotation)\n{\n    ESP_RETURN_ON_FALSE(s_ctx.inited, ESP_ERR_INVALID_STATE, TAG, \"Adapter not initialized\");\n    ESP_RETURN_ON_FALSE(disp, ESP_ERR_INVALID_ARG, TAG, \"Display handle cannot be NULL\");\n    return display_manager_set_rotation(disp, rotation);\n}\n\nlv_display_t *esp_lv_adapter_register_display(const esp_lv_adapter_display_config_t *config)\n{"
            adapter_core_patched
            "${adapter_core_src}"
        )
        if(NOT adapter_core_patched STREQUAL adapter_core_src)
            file(WRITE "${esp_lvgl_adapter_core}" "${adapter_core_patched}")
        endif()
    endif()
endif()

# Touch coordinates must follow runtime rotation changes. Only the LVGL 9
# implementation (the first half of this file) is used by this project.
set(esp_lvgl_adapter_touch
    "${esp_lvgl_adapter_dir}/src/input/esp_lv_adapter_input_touch.c")
if(EXISTS "${esp_lvgl_adapter_touch}")
    file(READ "${esp_lvgl_adapter_touch}" adapter_touch_src)
    string(REPLACE "\r\n" "\n" adapter_touch_src "${adapter_touch_src}")
    string(FIND "${adapter_touch_src}" "touch_map_rotation(" adapter_touch_rotation_pos)
    if(adapter_touch_rotation_pos EQUAL -1)
        string(FIND "${adapter_touch_src}" "lv_indev_t *esp_lv_adapter_register_touch(" adapter_touch_reg_first)
        string(FIND "${adapter_touch_src}" "lv_indev_t *esp_lv_adapter_register_touch(" adapter_touch_reg_last REVERSE)
        if(adapter_touch_reg_first GREATER -1 AND NOT adapter_touch_reg_first EQUAL adapter_touch_reg_last)
            string(SUBSTRING "${adapter_touch_src}" 0 ${adapter_touch_reg_last} adapter_touch_head)
            string(SUBSTRING "${adapter_touch_src}" ${adapter_touch_reg_last} -1 adapter_touch_tail)
            set(adapter_touch_irq_anchor "    bool with_irq;                      /*!< Whether interrupt mode is enabled */\n")
            string(FIND "${adapter_touch_head}" "${adapter_touch_irq_anchor}" adapter_touch_irq_first)
            string(LENGTH "${adapter_touch_irq_anchor}" adapter_touch_irq_len)
            math(EXPR adapter_touch_irq_end "${adapter_touch_irq_first} + ${adapter_touch_irq_len}")
            string(SUBSTRING "${adapter_touch_head}" 0 ${adapter_touch_irq_end} adapter_touch_irq_prefix)
            string(SUBSTRING "${adapter_touch_head}" ${adapter_touch_irq_end} -1 adapter_touch_irq_suffix)
            string(REPLACE
                "${adapter_touch_irq_anchor}"
                "    bool with_irq;                      /*!< Whether interrupt mode is enabled */\n    bool raw_touch_physical;            /*!< Touch driver reports physical coordinates at registration */\n    esp_lv_adapter_rotation_t base_rotation; /*!< Rotation used when touch was initialized */\n"
                adapter_touch_patched
                "${adapter_touch_irq_prefix}"
            )
            string(APPEND adapter_touch_patched "${adapter_touch_irq_suffix}")
            file(READ "${CMAKE_CURRENT_LIST_DIR}/../patches/esp_lvgl_adapter_0.5.0/touch_rotation_helpers.c.inc"
                adapter_touch_helpers)
            string(REPLACE "\r\n" "\n" adapter_touch_helpers "${adapter_touch_helpers}")
            string(REPLACE
                "lv_indev_t *esp_lv_adapter_register_touch(const esp_lv_adapter_touch_config_t *config)\n{"
                "${adapter_touch_helpers}\nlv_indev_t *esp_lv_adapter_register_touch(const esp_lv_adapter_touch_config_t *config)\n{"
                adapter_touch_patched
                "${adapter_touch_patched}"
            )
            string(REPLACE
                "    touch_ctx->last_state = LV_INDEV_STATE_RELEASED;\n    touch_ctx->touch_sem = NULL;"
                "    touch_ctx->last_state = LV_INDEV_STATE_RELEASED;\n    touch_ctx->raw_touch_physical = (lv_display_get_rotation(config->disp) == LV_DISPLAY_ROTATION_0);\n    touch_ctx->base_rotation = touch_current_rotation(config->disp);\n    touch_ctx->touch_sem = NULL;"
                adapter_touch_patched
                "${adapter_touch_patched}"
            )
            string(REPLACE
                "                curr_points[i].y = (lv_coord_t)(touch_ctx->scale.y * touch_data[i].y);\n"
                "                curr_points[i].y = (lv_coord_t)(touch_ctx->scale.y * touch_data[i].y);\n                lv_display_t *display = lv_indev_get_display(indev_drv);\n                if (display && touch_ctx->raw_touch_physical) {\n                    curr_points[i] = touch_map_rotation(curr_points[i],\n                                                        touch_ctx->base_rotation,\n                                                        touch_current_rotation(display));\n                }\n"
                adapter_touch_patched
                "${adapter_touch_patched}"
            )
            string(REPLACE
                "            touch_ctx->last_point.y = (lv_coord_t)(touch_ctx->scale.y * touch_data[0].y);\n"
                "            touch_ctx->last_point.y = (lv_coord_t)(touch_ctx->scale.y * touch_data[0].y);\n            lv_display_t *display = lv_indev_get_display(indev_drv);\n            if (display && touch_ctx->raw_touch_physical) {\n                touch_ctx->last_point = touch_map_rotation(touch_ctx->last_point,\n                                                           touch_ctx->base_rotation,\n                                                           touch_current_rotation(display));\n            }\n"
                adapter_touch_patched
                "${adapter_touch_patched}"
            )
            string(APPEND adapter_touch_patched "${adapter_touch_tail}")
            if(NOT adapter_touch_patched STREQUAL adapter_touch_src)
                file(WRITE "${esp_lvgl_adapter_touch}" "${adapter_touch_patched}")
            endif()
        endif()
    endif()
endif()

# Optional P9 hardware-verification hook. The bridge reports each newly presented
# RGB front buffer through a weak callback only when APP_ENABLE_DEVICE_VERIFY=1.
# Production builds compile the hook to an empty statement.
set(esp_lvgl_adapter_bridge_v9
    "${PROJECT_DIR}/managed_components/espressif__esp_lvgl_adapter/src/display/bridge/v9/lvgl_bridge_v9.c")
if(EXISTS "${esp_lvgl_adapter_bridge_v9}")
    file(READ "${esp_lvgl_adapter_bridge_v9}" adapter_bridge_src)
    string(REPLACE "\r\n" "\n" adapter_bridge_src "${adapter_bridge_src}")
    set(adapter_bridge_patched "${adapter_bridge_src}")
    string(FIND "${adapter_bridge_src}" "APP_DEVICE_VERIFY_NOTE_FRAME(disp" adapter_verify_hook_pos)
    if(adapter_verify_hook_pos EQUAL -1)
        string(REPLACE
            "#define COLOR_BYTES_RGB888         (3)     /* Bytes per pixel for RGB888 */"
            "#define COLOR_BYTES_RGB888         (3)     /* Bytes per pixel for RGB888 */\n\n#if defined(APP_ENABLE_DEVICE_VERIFY) && APP_ENABLE_DEVICE_VERIFY\nextern void app_device_verify_on_frame(lv_display_t *disp, const void *fb);\n#define APP_DEVICE_VERIFY_NOTE_FRAME(_disp, _fb) app_device_verify_on_frame((_disp), (_fb))\n#else\n#define APP_DEVICE_VERIFY_NOTE_FRAME(_disp, _fb) do { (void)(_disp); (void)(_fb); } while (0)\n#endif"
            adapter_bridge_hook_decl
            "${adapter_bridge_src}"
        )
        string(REPLACE
            "impl->disp_fb = impl->draw_fb;"
            "impl->disp_fb = impl->draw_fb;\n            APP_DEVICE_VERIFY_NOTE_FRAME(disp, impl->disp_fb);"
            adapter_bridge_patched
            "${adapter_bridge_hook_decl}"
        )
    endif()
    string(FIND "${adapter_bridge_patched}" "display_bridge_v9_get_presented_buffer(" adapter_front_buffer_pos)
    if(adapter_front_buffer_pos EQUAL -1)
        string(REPLACE "        APP_DEVICE_VERIFY_NOTE_FRAME(disp, color_map);\n" "" adapter_bridge_patched "${adapter_bridge_patched}")
        string(REPLACE
            "        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);\n    }\n\n    display_manager_flush_ready(disp);"
            "        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);\n        impl->disp_fb = color_map;\n        APP_DEVICE_VERIFY_NOTE_FRAME(disp, color_map);\n    }\n\n    display_manager_flush_ready(disp);"
            adapter_bridge_patched "${adapter_bridge_patched}")
        string(REPLACE
            "    /* Unregister old VSYNC callbacks before updating panel */"
            "    const bool rotation_changed = impl->cfg.base.profile.rotation != cfg->base.profile.rotation;\n\n    /* Unregister old VSYNC callbacks before updating panel */"
            adapter_bridge_patched "${adapter_bridge_patched}")
        string(REPLACE
            "    /* Re-register VSYNC callbacks for new panel */"
            "    if (rotation_changed && cfg->base.profile.rotation == ESP_LV_ADAPTER_ROTATE_0) {\n        impl->disp_fb = cfg->frame_buffers[1];\n    }\n\n    /* Re-register VSYNC callbacks for new panel */"
            adapter_bridge_patched "${adapter_bridge_patched}")
        string(APPEND adapter_bridge_patched "\n#if LVGL_VERSION_MAJOR >= 9\nvoid *display_bridge_v9_get_presented_buffer(esp_lv_adapter_display_bridge_t *bridge)\n{\n    esp_lv_adapter_display_bridge_v9_t *impl = (esp_lv_adapter_display_bridge_v9_t *)bridge;\n    return impl->disp_fb ? impl->disp_fb : impl->cfg.frame_buffers[0];\n}\n#endif\n")
    endif()
    if(NOT adapter_bridge_patched STREQUAL adapter_bridge_src)
        file(WRITE "${esp_lvgl_adapter_bridge_v9}" "${adapter_bridge_patched}")
    endif()
endif()

idf_component_register(
    SRCS ${srcs}
    INCLUDE_DIRS ${include_dirs}
    REQUIRES driver esp_driver_uart espressif__button esp_lvgl_adapter esp_lv_decoder esp_lv_fs esp_mmap_assets hw_init esp_hid nvs_flash bt esp_event heap esp_psram esp_timer esp_system
)

foreach(asset_source IN LISTS mmap_asset_sources)
    get_filename_component(asset_name "${asset_source}" NAME)
    set(asset_input "${CMAKE_CURRENT_LIST_DIR}/assets/${asset_source}")
    set(asset_output "${mmap_asset_build_dir}/${asset_name}")
    list(APPEND mmap_asset_files "${asset_output}")
    add_custom_command(
        OUTPUT "${asset_output}"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${mmap_asset_build_dir}"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${asset_input}" "${asset_output}"
        DEPENDS "${asset_input}"
        VERBATIM
    )
endforeach()
add_custom_target(app_mmap_assets_prepare DEPENDS ${mmap_asset_files})

# ESP-IDF v6.0.1 does not expose esp_timer_stop_blocking(), but esp_lvgl_adapter
# v0.4.3 uses it when building against IDF 6.x. Inject a compatibility prototype
# for that managed component and provide a weak fallback implementation in main.
idf_component_get_property(esp_lvgl_adapter_lib espressif__esp_lvgl_adapter COMPONENT_LIB)
target_compile_options(${esp_lvgl_adapter_lib} PRIVATE
    "SHELL:-include ${CMAKE_CURRENT_LIST_DIR}/esp_timer_stop_blocking_compat.h"
)
string(CONCAT mmap_assets_pack_command "spi" "ffs_create_partition_assets")
cmake_language(CALL ${mmap_assets_pack_command}
    assets
    "${mmap_asset_build_dir}"
    FLASH_IN_PROJECT
    MMAP_FILE_SUPPORT_FORMAT ".png,.ttf"
    IMPORT_INC_PATH "${CMAKE_CURRENT_BINARY_DIR}"
    DEPENDS app_mmap_assets_prepare
)

# Optional: idf.py build -DAPP_ENABLE_COLOR_TEST=1
if(DEFINED APP_ENABLE_COLOR_TEST)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE APP_ENABLE_COLOR_TEST=${APP_ENABLE_COLOR_TEST})
endif()

if(APP_ENABLE_DEVICE_VERIFY)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE APP_ENABLE_DEVICE_VERIFY=1)
    target_compile_definitions(${esp_lvgl_adapter_lib} PRIVATE APP_ENABLE_DEVICE_VERIFY=1)
endif()
