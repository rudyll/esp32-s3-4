# Smart Door Panel

ESP32-S3 Touch LCD 4" 智能门锁面板，运行 LVGL 9 + ESP-IDF 5.5。
Home Assistant WebSocket 集成，iOS 风界面，支持中文。

## 功能

- **主页** — 时间/农历/天气/室内外温湿度 PM2.5/灯光空调计数
- **场景** — 一键执行 HA 场景（关灯、关空调、会客、观影、温馨等）
- **音乐** — 控制 Music Assistant / Denon AVR（播放/暂停/曲目/音量/shuffle）
- **门锁** — 大按钮一键开门（XL9535 继电器）

## 硬件

- **板卡**：Waveshare ESP32-S3-Touch-LCD-4 V4.0（4 寸 480×480 RGB IPS + 电容触摸）
- **触摸**：GT911（I2C @ 50 kHz）
- **IO 扩展**：XL9535（继电器控制） + CH32V003（SYS_EN 等）
- **PSRAM**：8 MB
- **Flash**：16 MB

## 构建 / 烧录

```bash
# 1. 装 ESP-IDF v5.5.x
. ~/esp/esp-idf/export.sh

# 2. 复制 secrets 模板，填入你的 HA token / IP
cp main/secrets.h.example main/secrets.h
$EDITOR main/secrets.h

# 3. 拉依赖
idf.py reconfigure

# 4. 应用补丁（见 PATCHES.md，否则触摸偶发卡死、I2C bus 挂死）

# 5. 编译 + 烧录
idf.py -p /dev/cu.usbmodemXXX flash monitor
```

## 隐私

- `main/secrets.h` 含 HA token 和内网 IP，被 `.gitignore` 排除
- 提交前请用 `git diff --cached` 二次确认无敏感信息
- 实体 ID（如 `light.shu_fang_tai_deng_*`）会暴露智能家居布局，但本身不是凭证

## 文档

- `PATCHES.md` — managed_components / ESP-IDF 必要补丁清单
- `progress.md` — 开发历程记录（如有）
