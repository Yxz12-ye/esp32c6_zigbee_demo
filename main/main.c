#include <stdio.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_zigbee_core.h"
#include "ha/esp_zigbee_ha_standard.h"
#include "esp_mac.h"
#include "zboss_api.h"
#include "esp_zigbee_type.h"
#include "nvs_flash.h"
#include "esp_log.h"
#include "esp_check.h"

// 协调模式
#ifndef ZB_COORDINATOR_ROLE
#error "Zigbee coordinator mode is not selected in Tools->Zigbee mode"
#endif

static const char *TAG = "ESP_ZB_ON_OFF_LIGHT";

// 固定pan ID 和 信道
#define CHANNEL 0x02000000 // 25 0x19 计算方式为 (1<<信道) ,25 信道就是(1<<25)=0x02000000
#define PAN_ID 0xFFFF      // 看笔记
#define HA_ESP_SENSOR_ENDPOINT 10

#define ZCZR_MAX_CHILDREN 100
#define INSTALLCODE_POLICY_ENABLE false

static void bdb_start_top_level_commissioning_cb(uint8_t mode_mask)
{
    ESP_RETURN_ON_FALSE(esp_zb_bdb_start_top_level_commissioning(mode_mask) == ESP_OK, , TAG, "Failed to start Zigbee commissioning");
}

static void configure_end_device(void)
{
    // 设备描述符
    esp_zb_endpoint_config_t simple_desc = {
        .endpoint = 10,
        .app_profile_id = ESP_ZB_AF_HA_PROFILE_ID,
        .app_device_id = 0x0000,
        .app_device_version = 0,
    };

    // 创建集群
    esp_zb_cluster_list_t *cluster_list = esp_zb_zcl_cluster_list_create();

    // 添加基本集群
    esp_zb_basic_cluster_cfg_t basic_cluster_cfg = {
        .zcl_version = ESP_ZB_ZCL_BASIC_ZCL_VERSION_DEFAULT_VALUE,
        .power_source = ESP_ZB_ZCL_BASIC_POWER_SOURCE_BATTERY,
    };
    esp_zb_attribute_list_t *basic_attr_list = esp_zb_basic_cluster_create(&basic_cluster_cfg);
    esp_zb_cluster_list_add_basic_cluster(cluster_list, basic_attr_list, ESP_ZB_ZCL_CLUSTER_SERVER_ROLE);

    // 注册设备
    esp_zb_ep_list_t *ep_list = esp_zb_ep_list_create();
    esp_zb_ep_list_add_ep(ep_list, cluster_list, simple_desc);
    esp_zb_device_register(ep_list);
}

static void zigbee_init(void *pvParameters)
{
    // ED角色初始化配置
    esp_zb_cfg_t network_config = {
        .esp_zb_role = ESP_ZB_DEVICE_TYPE_ED,             // COORDINATOR:协调器
                                                          // ED:终端设备
                                                          // ROUTER:路由器
        .install_code_policy = INSTALLCODE_POLICY_ENABLE, // Zigbee 3.0 引入的一种安全机制
                                                          // 具体看笔记
        .nwk_cfg = {
            .zed_cfg = {
                .ed_timeout = ESP_ZB_ED_AGING_TIMEOUT_64MIN, // ED超时时间,
                                                             // 超过该时间没有收到任何信息就会认为终端离线了
                .keep_alive = 3000                           // 让协调器或父设备认为自己还活着(3000秒发一次保活信息,类似WebSocket)
            }}};
    // Zigbee协议栈的初始化
    esp_zb_init(&network_config);

    // 工作周期内全局固定信道
    esp_zb_set_primary_network_channel_set(CHANNEL);
    configure_end_device();

    // ESP_ERROR_CHECK用于检查函数返回值
    // 启动Zigbee协议栈，不启用自动恢复模式
    // （这种模式下，设备会在断电重启后尝试从 NVRAM 中恢复之前的网络状态（如网络参数、设备角色等）
    ESP_ERROR_CHECK(esp_zb_start(false));
    esp_zb_stack_main_loop();
}

void setup()
{
    // 设置为本地射频模式以及无外部主机连接。
    esp_zb_platform_config_t config = {
        .radio_config = {
            .radio_mode = ZB_RADIO_MODE_NATIVE,
        }, // 默认无线电配置
        .host_config = {
            .host_connection_mode = ZB_HOST_CONNECTION_MODE_NONE,
        }, // 默认主机配置
    };
    ESP_ERROR_CHECK(nvs_flash_init());
    ESP_ERROR_CHECK(esp_zb_platform_config(&config));
    // 如果将zigbee_init中的代码直接放入setup()会导致卡机
    // 所以需要使zigbee_loop运行在独立的任务中，不会阻塞主线程
    xTaskCreate(zigbee_init, "Zigbee_main", 4096, NULL, 5, NULL);
}

// Signal处理函数
void esp_zb_app_signal_handler(esp_zb_app_signal_t *signal_struct)
{
    uint32_t *p_sg_p = signal_struct->p_app_signal;       // 应用信号指针
    esp_err_t err_status = signal_struct->esp_err_status; // 错误状态
    esp_zb_app_signal_type_t sig_type = *p_sg_p;          // 信号类型

    switch (sig_type)
    {
    case ESP_ZB_ZDO_SIGNAL_SKIP_STARTUP:
        ESP_LOGI(TAG, "Initialize Zigbee stack");
        esp_zb_bdb_start_top_level_commissioning(ESP_ZB_BDB_MODE_INITIALIZATION); // 初始化Zigbee调试
        break;
    case ESP_ZB_BDB_SIGNAL_DEVICE_FIRST_START: // 设备首次启动
    case ESP_ZB_BDB_SIGNAL_DEVICE_REBOOT:      // 设备重启
        if (err_status == ESP_OK)
        {
            ESP_LOGI(TAG, "Device started up in %s factory-reset mode", esp_zb_bdb_is_factory_new() ? "" : "non");
            if (esp_zb_bdb_is_factory_new())
            {
                ESP_LOGI(TAG, "Start network steering"); // 开始网络引导
                esp_zb_bdb_start_top_level_commissioning(ESP_ZB_BDB_MODE_NETWORK_STEERING);
            }
            else
            {
                ESP_LOGI(TAG, "Device rebooted"); // 设备重启
            }
        }
        else
        {
            /* 调试失败 */
            ESP_LOGW(TAG, "Failed to initialize Zigbee stack (status: %s)", esp_err_to_name(err_status));
        }
        break;
    case ESP_ZB_BDB_SIGNAL_STEERING: // 网络引导信号
        if (err_status == ESP_OK)
        {
            esp_zb_ieee_addr_t extended_pan_id; // 扩展PAN ID
            esp_zb_get_extended_pan_id(extended_pan_id);
            ESP_LOGI(TAG, "Joined network successfully (Extended PAN ID: %02x:%02x:%02x:%02x:%02x:%02x:%02x:%02x, PAN ID: 0x%04hx, Channel:%d, Short Address: 0x%04hx)",
                     extended_pan_id[7], extended_pan_id[6], extended_pan_id[5], extended_pan_id[4],
                     extended_pan_id[3], extended_pan_id[2], extended_pan_id[1], extended_pan_id[0],
                     esp_zb_get_pan_id(), esp_zb_get_current_channel(), esp_zb_get_short_address()); // 成功加入网络日志
        }
        else
        {
            ESP_LOGI(TAG, "Network steering was not successful (status: %s)", esp_err_to_name(err_status));
            // 1秒后重新尝试网络引导
            esp_zb_scheduler_alarm((esp_zb_callback_t)bdb_start_top_level_commissioning_cb, ESP_ZB_BDB_MODE_NETWORK_STEERING, 1000);
        }
        break;
    default:
        ESP_LOGI(TAG, "ZDO signal: %s (0x%x), status: %s", esp_zb_zdo_signal_to_string(sig_type), sig_type,
                 esp_err_to_name(err_status)); // 其他ZDO信号处理
        break;
    }
}

void app_main(void)
{
    setup();
    while (true)
    {
        /* code */
    }
}