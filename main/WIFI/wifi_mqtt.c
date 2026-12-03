#include "wifi_mqtt.h"
#include "mqtt_client.h"

#include "string.h"
#include "esp_event.h"
#include "esp_log.h"


static const char *ROOT_CA_CERT =
"-----BEGIN CERTIFICATE-----\n"
"MIIDjjCCAnagAwIBAgIQAzrx5qcRqaC7KGSxHQn65TANBgkqhkiG9w0BAQsFADBh\n"
"MQswCQYDVQQGEwJVUzEVMBMGA1UEChMMRGlnaUNlcnQgSW5jMRkwFwYDVQQLExB3\n"
"d3cuZGlnaWNlcnQuY29tMSAwHgYDVQQDExdEaWdpQ2VydCBHbG9iYWwgUm9vdCBH\n"
"MjAeFw0xMzA4MDExMjAwMDBaFw0zODAxMTUxMjAwMDBaMGExCzAJBgNVBAYTAlVT\n"
"MRUwEwYDVQQKEwxEaWdpQ2VydCBJbmMxGTAXBgNVBAsTEHd3dy5kaWdpY2VydC5j\n"
"b20xIDAeBgNVBAMTF0RpZ2lDZXJ0IEdsb2JhbCBSb290IEcyMIIBIjANBgkqhkiG\n"
"9w0BAQEFAAOCAQ8AMIIBCgKCAQEAuzfNNNx7a8myaJCtSnX/RrohCgiN9RlUyfuI\n"
"2/Ou8jqJkTx65qsGGmvPrC3oXgkkRLpimn7Wo6h+4FR1IAWsULecYxpsMNzaHxmx\n"
"1x7e/dfgy5SDN67sH0NO3Xss0r0upS/kqbitOtSZpLYl6ZtrAGCSYP9PIUkY92eQ\n"
"q2EGnI/yuum06ZIya7XzV+hdG82MHauVBJVJ8zUtluNJbd134/tJS7SsVQepj5Wz\n"
"tCO7TG1F8PapspUwtP1MVYwnSlcUfIKdzXOS0xZKBgyMUNGPHgm+F6HmIcr9g+UQ\n"
"vIOlCsRnKPZzFBQ9RnbDhxSJITRNrw9FDKZJobq7nMWxM4MphQIDAQABo0IwQDAP\n"
"BgNVHRMBAf8EBTADAQH/MA4GA1UdDwEB/wQEAwIBhjAdBgNVHQ4EFgQUTiJUIBiV\n"
"5uNu5g/6+rkS7QYXjzkwDQYJKoZIhvcNAQELBQADggEBAGBnKJRvDkhj6zHd6mcY\n"
"1Yl9PMWLSn/pvtsrF9+wX3N3KjITOYFnQoQj8kVnNeyIv/iPsGEMNKSuIEyExtv4\n"
"NeF22d+mQrvHRAiGfzZ0JFrabA0UWTW98kndth/Jsw1HKj2ZL7tcu7XUIOGZX1NG\n"
"Fdtom/DzMNU+MeKNhJ7jitralj41E6Vf8PlwUHBHQRFXGU7Aj64GxJUTFy8bJZ91\n"
"8rGOmaFvE7FBcf6IKshPECBV1/MUReXgRPTqh5Uykw7+U0b6LJ3/iyK5S9kJRaTe\n"
"pLiaWN0bfVKfjllDiIGknibVb63dDcY3fe0Dkhvld1927jyNxF1WW6LZZm6zNTfl\n"
"MrY=\n"
"-----END CERTIFICATE-----\n";

static const char *TAG ="WIFI_MQTT";  

/*---------------MQTT参数内容---------------------------------*/
#define MQTT_BROKER_UEL  "mqtts://sf919ca9.ala.cn-shenzhen.emqxsl.cn"
//EMQX Serverless 地址 （必须要到mqtt ://前缀 ，代表TLS加密）
#define MQTT_PORT    8883

#define MQTT_USERNAME  "esp_camera_001"
#define MQTT_PASSWORD  "123456"

#define MQTT_CLIENT_ID  "esp32_s3_01"

#define TOPIC_PUBLISH  "esp32/device/status"
#define TOPIC_ALERT    "esp32/device/alert"
#define TOPIC_SUBSCRIBE  "esp32/device/cmd"

static esp_mqtt_client_handle_t s_mqtt_client =NULL;
static volatile bool s_mqtt_connected = false;



void mqtt_event_handler(void* event_handler_arg,
                                    esp_event_base_t event_base,
                                    int32_t event_id,
                                    void* event_data)
{
    esp_mqtt_event_handle_t event =event_data;
    s_mqtt_client  =event->client;

    switch((esp_mqtt_event_id_t )event_id)
    {
        case MQTT_EVENT_CONNECTED:
            s_mqtt_connected = true;
            ESP_LOGI(TAG,"MQTT 连接成功");
            esp_mqtt_client_subscribe(s_mqtt_client,TOPIC_SUBSCRIBE,0);
            ESP_LOGI(TAG,"已订阅主题：%s",TOPIC_SUBSCRIBE);
            //发送测试消息
            esp_mqtt_client_publish(s_mqtt_client,TOPIC_PUBLISH,"ESP32 online",0,1,0);
        break;

        case MQTT_EVENT_DISCONNECTED:
            s_mqtt_connected = false;
            ESP_LOGI(TAG,"MQTT 连接断开");

        break;

        case MQTT_EVENT_DATA:
            ESP_LOGI(TAG,"MQTT 收到消息");
            ESP_LOGI(TAG,"主题=%.*s",event->topic_len,event->topic);
            ESP_LOGI(TAG,"内容=%.*s",event->data_len,event->data);
            break;
        case MQTT_EVENT_ERROR:
            ESP_LOGI(TAG,"MQTT 连接错误");
            break;
        default:
            break;
    }
}

void wifi_mqtt_init(void)
{
    ESP_LOGI("WIFI_MQTT","wifi_mqtt_init start");


    esp_mqtt_client_config_t mqtt_cfg =
    {
        .broker.address.uri = MQTT_BROKER_UEL,
        .broker.verification.certificate = ROOT_CA_CERT,

        .credentials.client_id = MQTT_CLIENT_ID,
        .credentials.username = MQTT_USERNAME,
        .credentials.authentication.password =MQTT_PASSWORD,

        .session.keepalive =60,
        
    };
    s_mqtt_client = esp_mqtt_client_init(&mqtt_cfg);
    esp_mqtt_client_register_event(s_mqtt_client,
                                    MQTT_EVENT_ANY,
                                    mqtt_event_handler,
                                    NULL);
    esp_mqtt_client_start(s_mqtt_client); 
    ESP_LOGI(TAG,"MQTT 客户端已启动");                        

}

void wifi_mqtt_publish_alert(const char *msg)
{
    if (!s_mqtt_connected || s_mqtt_client == NULL || msg == NULL) {
        return;
    }
    esp_mqtt_client_publish(s_mqtt_client, TOPIC_ALERT, msg, 0, 1, 0);
}


