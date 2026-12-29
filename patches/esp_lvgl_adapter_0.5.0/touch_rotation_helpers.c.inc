static esp_lv_adapter_rotation_t touch_current_rotation(lv_display_t *display)
{
    esp_lv_adapter_display_node_t *node = display_manager_get_node(display);
    return node ? node->cfg.base.profile.rotation : ESP_LV_ADAPTER_ROTATE_0;
}

static lv_point_t touch_map_rotation(lv_point_t point,
                                     esp_lv_adapter_rotation_t from,
                                     esp_lv_adapter_rotation_t to)
{
    if (from == to) {
        return point;
    }

    const int32_t physical_w = 800;
    const int32_t physical_h = 480;
    int32_t physical_x = point.x;
    int32_t physical_y = point.y;

    switch (from) {
    case ESP_LV_ADAPTER_ROTATE_90:
        physical_x = physical_w - 1 - point.y;
        physical_y = point.x;
        break;
    case ESP_LV_ADAPTER_ROTATE_180:
        physical_x = physical_w - 1 - point.x;
        physical_y = physical_h - 1 - point.y;
        break;
    case ESP_LV_ADAPTER_ROTATE_270:
        physical_x = point.y;
        physical_y = physical_h - 1 - point.x;
        break;
    default:
        break;
    }

    lv_point_t mapped = point;
    switch (to) {
    case ESP_LV_ADAPTER_ROTATE_90:
        mapped.x = physical_y;
        mapped.y = physical_w - 1 - physical_x;
        break;
    case ESP_LV_ADAPTER_ROTATE_180:
        mapped.x = physical_w - 1 - physical_x;
        mapped.y = physical_h - 1 - physical_y;
        break;
    case ESP_LV_ADAPTER_ROTATE_270:
        mapped.x = physical_h - 1 - physical_y;
        mapped.y = physical_x;
        break;
    default:
        mapped.x = physical_x;
        mapped.y = physical_y;
        break;
    }
    return mapped;
}
