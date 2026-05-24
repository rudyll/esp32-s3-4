# 必要补丁

`managed_components/` 被 .gitignore 排除（200MB），ESP-IDF 也在 IDE 外。
首次 clone + `idf.py reconfigure` 之后，**以下补丁必须手工应用**，否则会有触摸卡死、I2C bus 永挂死等严重问题。

---

## 补丁 1：ESP-IDF panel_io_i2c v2 超时

**文件**：`$IDF_PATH/components/esp_lcd/i2c/esp_lcd_panel_io_i2c_v2.c`

**改动**：把所有 `i2c_master_*` 调用的最后一个参数（`xfer_timeout_ms`）从 `-1`（无穷等待）改成 `300` 毫秒。

**为什么**：GT911 触摸偶尔让 I2C bus stuck-low，原代码会无限挂在 LVGL 任务里，直接卡死整个 UI。300ms 超时让调用方能 timeout 返回并尝试 `i2c_master_bus_reset()` 恢复。

```diff
- ESP_GOTO_ON_ERROR(i2c_master_transmit_receive(... , -1), ...);
+ ESP_GOTO_ON_ERROR(i2c_master_transmit_receive(... , 300), ...);

- ESP_GOTO_ON_ERROR(i2c_master_receive(... , -1), ...);
+ ESP_GOTO_ON_ERROR(i2c_master_receive(... , 300), ...);

- ESP_GOTO_ON_ERROR(i2c_master_multi_buffer_transmit(... , -1), ...);
+ ESP_GOTO_ON_ERROR(i2c_master_multi_buffer_transmit(... , 300), ...);
```

---

## 补丁 2：esp_lvgl_port 触摸解耦

**文件**：`managed_components/espressif__esp_lvgl_port/src/lvgl9/esp_lvgl_port_touch.c`

**改动**：触摸读取从 LVGL 任务解耦到独立 CPU 1 任务，LVGL 只读原子缓存。失败时自动 `i2c_master_bus_reset`，连续 5 次失败 `esp_restart`。

**为什么**：即使 I2C 偶发失败（即使有 300ms 超时），原同步设计会让 LVGL 卡 300ms × n 次。解耦后 UI 永远不卡，只是触摸丢几帧。

详见提交记录或 `services/` 下旧的 `esp_lvgl_port_touch.c` 备份。

---

## 补丁 3：BSP 触摸 / IO 扩展 I2C 速率 50 kHz

**文件 A**：`managed_components/waveshare__esp32_s3_touch_lcd_4/esp32_s3_touch_lcd_4.c`

```diff
- tp_io_config.scl_speed_hz = 100000;
+ tp_io_config.scl_speed_hz = 50000;   /* 强制 50kHz：外接继电器后 100k 偶发超时 */
```

**文件 B**：`managed_components/waveshare__custom_io_expander_ch32v003/custom_io_expander_ch32v003.c`

```diff
- #define I2C_CLK_SPEED  (100000)
+ #define I2C_CLK_SPEED  (50000)   /* 50kHz：外接继电器后 100k 偶发超时 */
```

**为什么**：100 kHz 在外接继电器板后 I2C 信号完整性变差。50 kHz 容忍度更大。

---

## 应用顺序

1. `git clone` 本仓库
2. `cp main/secrets.h.example main/secrets.h && $EDITOR main/secrets.h`
3. `idf.py reconfigure`  ← 自动拉 managed_components
4. 按上述补丁手工 patch（或写脚本批量 sed）
5. `idf.py build flash monitor`

未来若添加 OTA 部分需要的 partition table 改动，参考 `partitions.csv`。
