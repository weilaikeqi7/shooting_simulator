esp_err_t display_manager_set_rotation(lv_display_t *disp,
                                       esp_lv_adapter_rotation_t rotation)
{
#if LVGL_VERSION_MAJOR < 9
    (void)disp;
    (void)rotation;
    return ESP_ERR_NOT_SUPPORTED;
#else
    extern void *display_bridge_v9_get_presented_buffer(esp_lv_adapter_display_bridge_t *bridge);
    ESP_RETURN_ON_FALSE(disp, ESP_ERR_INVALID_ARG, TAG, "Invalid display handle");
    ESP_RETURN_ON_FALSE(rotation == ESP_LV_ADAPTER_ROTATE_0 ||
                        rotation == ESP_LV_ADAPTER_ROTATE_90 ||
                        rotation == ESP_LV_ADAPTER_ROTATE_180 ||
                        rotation == ESP_LV_ADAPTER_ROTATE_270,
                        ESP_ERR_INVALID_ARG, TAG, "Invalid rotation");

    esp_lv_adapter_display_node_t *node = display_manager_find_node(disp);
    ESP_RETURN_ON_FALSE(node, ESP_ERR_NOT_FOUND, TAG, "Display not found");
    ESP_RETURN_ON_FALSE(node->bridge, ESP_ERR_INVALID_STATE, TAG, "Display bridge missing");

    if (node->cfg.base.profile.rotation == rotation) {
        return ESP_OK;
    }

    ESP_RETURN_ON_FALSE(node->cfg.base.profile.interface == ESP_LV_ADAPTER_PANEL_IF_RGB,
                        ESP_ERR_NOT_SUPPORTED, TAG, "Runtime rotation requires RGB panel");
    ESP_RETURN_ON_FALSE(node->cfg.base.tear_avoid_mode == ESP_LV_ADAPTER_TEAR_AVOID_MODE_DOUBLE_DIRECT,
                        ESP_ERR_NOT_SUPPORTED, TAG, "Runtime rotation requires DOUBLE_DIRECT mode");
    ESP_RETURN_ON_FALSE(node->cfg.base.profile.mono_layout == ESP_LV_ADAPTER_MONO_LAYOUT_NONE,
                        ESP_ERR_NOT_SUPPORTED, TAG, "Runtime rotation does not support monochrome layout");

    esp_err_t ret = display_manager_wait_flush_done(disp, 5000);
    ESP_RETURN_ON_ERROR(ret, TAG, "Wait for flush failed");

    size_t color_size = lv_color_format_get_size(lv_display_get_color_format(disp));
    if (node->cfg.frame_buffer_count < 3 || !node->cfg.frame_buffers[2]) {
        memset(node->cfg.frame_buffers, 0, sizeof(node->cfg.frame_buffers));
        node->cfg.frame_buffer_count = 0;
        ESP_RETURN_ON_FALSE(display_manager_fetch_panel_frame_buffers(node, 3, color_size),
                            ESP_ERR_NOT_SUPPORTED, TAG, "RGB panel must provide three frame buffers");
    }

    const esp_lv_adapter_rotation_t old_rotation = node->cfg.base.profile.rotation;
    void *old_buffers[3] = { node->cfg.frame_buffers[0], node->cfg.frame_buffers[1],
                            node->cfg.frame_buffers[2] };
    void *front = display_bridge_v9_get_presented_buffer(node->bridge);
    ESP_RETURN_ON_FALSE(front == old_buffers[0] || front == old_buffers[1] || front == old_buffers[2],
                        ESP_ERR_INVALID_STATE, TAG, "Displayed framebuffer unknown");
    node->cfg.frame_buffers[1] = front;
    unsigned spare_index = 0;
    for (unsigned index = 0; index < 3; index++) {
        if (old_buffers[index] != front) {
            node->cfg.frame_buffers[spare_index] = old_buffers[index];
            spare_index = 2;
        }
    }
    node->cfg.base.profile.rotation = rotation;

    if (node->bridge->update_panel) {
        ret = node->bridge->update_panel(node->bridge, &node->cfg);
        if (ret != ESP_OK) {
            node->cfg.base.profile.rotation = old_rotation;
            memcpy(node->cfg.frame_buffers, old_buffers, sizeof(old_buffers));
            (void)node->bridge->update_panel(node->bridge, &node->cfg);
            return ret;
        }
    }

    /* The bridge performs panel rotation; LVGL only changes its logical size. */
    lv_display_set_rotation(disp, LV_DISPLAY_ROTATION_0);
    lv_display_set_resolution(disp,
                              (rotation == ESP_LV_ADAPTER_ROTATE_90 ||
                               rotation == ESP_LV_ADAPTER_ROTATE_270)
                                  ? node->cfg.base.profile.ver_res
                                  : node->cfg.base.profile.hor_res,
                              (rotation == ESP_LV_ADAPTER_ROTATE_90 ||
                               rotation == ESP_LV_ADAPTER_ROTATE_270)
                                  ? node->cfg.base.profile.hor_res
                                  : node->cfg.base.profile.ver_res);

    lv_ll_clear(&disp->sync_areas);
    ret = display_manager_rebind_draw_buffers(disp);
    ESP_RETURN_ON_ERROR(ret, TAG, "Failed to rebind LVGL draw buffers");

    lv_obj_t *screen = lv_display_get_screen_active(disp);
    if (screen) {
        lv_obj_invalidate(screen);
    }
    ESP_LOGI(TAG, "Display rotation changed to %d (logical %dx%d)", (int)rotation,
             (int)lv_display_get_horizontal_resolution(disp),
             (int)lv_display_get_vertical_resolution(disp));
    return ESP_OK;
#endif
}
