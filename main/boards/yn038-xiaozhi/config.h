#ifndef _BOARD_CONFIG_H_
#define _BOARD_CONFIG_H_

#include <driver/gpio.h>

#define AUDIO_INPUT_SAMPLE_RATE  16000
#define AUDIO_OUTPUT_SAMPLE_RATE 24000
#define AUDIO_I2S_METHOD_SIMPLEX

// INMP441 digital microphone
#define AUDIO_I2S_MIC_GPIO_WS   GPIO_NUM_4
#define AUDIO_I2S_MIC_GPIO_SCK  GPIO_NUM_5
#define AUDIO_I2S_MIC_GPIO_DIN  GPIO_NUM_6

// MAX98357A I2S amplifier
#define AUDIO_I2S_SPK_GPIO_DOUT GPIO_NUM_7
#define AUDIO_I2S_SPK_GPIO_BCLK GPIO_NUM_15
#define AUDIO_I2S_SPK_GPIO_LRCK GPIO_NUM_16

#define BOOT_BUTTON_GPIO GPIO_NUM_0

// Passive, read-only capture of the original environmental monitor's HT1621
// display bus. These pins never drive the old board.
#define HT1621_SNIFFER_ENABLED 1
#define HT1621_SNIFFER_GPIO_CS   GPIO_NUM_8
#define HT1621_SNIFFER_GPIO_WR   GPIO_NUM_9
#define HT1621_SNIFFER_GPIO_DATA GPIO_NUM_10

// Debian 常驻小智服务（经路由器 Tailscale 直连，不依赖本地电脑）。
// 定时上报 HT1621 读数给 Debian（Debian 自动缓存并同步至音箱），彩屏每 60 秒拉取天气与在线状态。
#define ENVIRONMENT_PUSH_URL "http://100.78.27.78:8003/internal/environment/push"
#define ENVIRONMENT_PUSH_INTERVAL_MS 5000
#define ENVIRONMENT_PUSH_ENABLED 1

#define DASHBOARD_URL "http://100.78.27.78:8003/internal/dashboard"
#define DASHBOARD_REFRESH_MS 60000

#endif  // _BOARD_CONFIG_H_
