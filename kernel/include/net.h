#ifndef MYVIBEOS_NET_H
#define MYVIBEOS_NET_H

#include "device.h"
#include "types.h"

struct net_device_info {
  int present;
  int registered;
  int driver_ready;
  int link_up;
  int selftest_ok;
  int ipv4_configured;
  int arp_valid;
  int last_ping_ok;
  char ifname[16];
  char device_name[16];
  char device_type[16];
  char last_irq_source[8];
  char last_rx_summary[32];
  char last_stack_event[32];
  char last_ping_target[16];
  uint8_t mac[6];
  uint8_t ipv4[4];
  uint8_t netmask[4];
  uint8_t gateway[4];
  uint8_t arp_mac[6];
  uint32_t transport_version;
  uint32_t features_accepted;
  uint32_t rx_queue_size;
  uint32_t tx_queue_size;
  uint32_t slot_index;
  uint64_t mmio_base;
  uint64_t irq_line;
  uint64_t tx_packets;
  uint64_t rx_packets;
  uint64_t tx_bytes;
  uint64_t rx_bytes;
  uint64_t tx_errors;
  uint64_t rx_errors;
  uint64_t irq_count;
  uint64_t last_irq_status;
  uint64_t arp_requests;
  uint64_t arp_replies;
  uint64_t icmp_echo_tx;
  uint64_t icmp_echo_rx;
  uint64_t last_ping_seq;
};

void net_init(void);
void net_print_info(void);
void net_print_status(void);
void net_print_diag(void);
void net_print_future(void);
int net_configure_ipv4(const char *ifname, const char *ipv4, const char *netmask);
int net_ping(const char *dest_ipv4, uint32_t count);
const struct net_device_info *net_primary_info(void);

#endif
