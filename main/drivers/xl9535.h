/*
 * xl9535.h — XL9535 / TCA9535 I2C 16位 IO 扩展驱动（最小版本）
 *
 * 用途：驱动外接的 1 路 I2C 继电器模块（XL9535-K1V5）
 * 总线：共享 BSP 的内部 I2C（SDA=15, SCL=7）
 * 地址：默认 0x20（A0/A1/A2 = GND）
 *
 * 寄存器：
 *   0x02/0x03  Output Port 0/1
 *   0x06/0x07  Configuration Port 0/1（0=输出，1=输入）
 *
 * 我们只用 P0_0 作输出驱动继电器，其他 15 路保留为输入（高阻态，安全默认）。
 */

#pragma once

#include "driver/i2c_master.h"
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/* I2C 地址（A0=A1=A2=GND） */
#define XL9535_DEFAULT_ADDR     0x20

typedef struct xl9535_dev_t *xl9535_handle_t;

/*
 * 初始化 XL9535
 *
 * @param bus    BSP I2C 主总线句柄（bsp_i2c_get_handle()）
 * @param addr   I2C 地址（一般 0x20）
 * @param out    返回的设备句柄
 *
 * 初始化后 P0_0 配置为输出，输出值为 0（继电器断开）。
 */
esp_err_t xl9535_init(i2c_master_bus_handle_t bus, uint8_t addr, xl9535_handle_t *out);

/*
 * 设置 P0_0 输出电平
 *
 * @param dev    设备句柄
 * @param level  0 = 低（继电器断开 / 取决于继电器板高低电平触发跳线），
 *               1 = 高
 */
esp_err_t xl9535_set_p0_0(xl9535_handle_t dev, int level);

#ifdef __cplusplus
}
#endif
