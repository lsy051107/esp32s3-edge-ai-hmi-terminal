#ifndef __WIFI_UDP_H
#define __WIFI_UDP_H

/* 接收回调：data/len = 收到的数据，from_ip/from_port = 来源 */
typedef void (*udp_recv_cb_t)(const char *data, int len, const char *from_ip, int from_port);

/**
 * @brief 初始化 UDP（建 socket、bind 本地端口、设目标地址，并创建发送/接收两个任务）
 * @param local_ip 本机 IP（只用于打印）
 * @param dest_ip  目标 IP
 * @param recv_cb  收到数据时的回调（可为 NULL）
 * @return 0 成功，<0 失败
 */
int wifi_udp_init(const char *local_ip, const char *dest_ip, udp_recv_cb_t recv_cb);

#endif