#pragma once
// Ramka Samsung SPF-107H (Mini Monitor) jako ekran sieciowy.
// POST /obraz (JPEG 1024x600, do 65522 B) -> ESP32-S3 USB host -> ramka.
#include <atomic>
#include <string>
#include "esp_http_server.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "usb/usb_host.h"
#include "esphome/core/component.h"

namespace esphome {
namespace samsung_spf {

class SamsungSPF : public Component {
 public:
  void setup() override;
  void dump_config() override;
  float get_setup_priority() const override { return setup_priority::AFTER_WIFI; }
  void set_port(uint16_t port) { this->port_ = port; }
  void set_key(const std::string &key) { this->key_ = key; }
  void set_resend_ms(uint32_t ms) { this->resend_ms_ = ms; }
  void set_stale_ms(uint32_t ms) { this->stale_ms_ = ms; }

  bool is_connected() const { return this->ready_; }  // ramka podlaczona
  bool is_fresh() const;                              // dostajemy obrazy
  uint32_t get_losses() const { return this->losses_; }

  // Jeden obieg petli USB; osobno, zeby dalo sie to testowac bez sprzetu.
  void step();

 protected:
  static constexpr size_t BLOCK = 65536;
  static constexpr size_t MAX_JPEG = BLOCK - 12 - 2;
  static constexpr size_t CHUNK = 4096;

  bool start_usb_();
  bool start_http_();
  static void daemon_task_(void *arg);
  static void frame_task_(void *arg);
  static void on_client_event_(const usb_host_client_event_msg_t *msg, void *arg);
  static void on_transfer_(usb_transfer_t *t);
  static esp_err_t http_image_(httpd_req_t *req);
  static esp_err_t http_status_(httpd_req_t *req);

  void open_(uint8_t address);
  void close_();
  void recover_();
  void port_off_();
  bool find_endpoint_();
  bool transfer_(usb_transfer_t *t, bool control, uint32_t timeout_ms);
  int control_in_(uint8_t type, uint8_t request, uint16_t value, uint16_t index, uint16_t length, uint32_t timeout_ms);
  bool send_(const uint8_t *jpeg, size_t length);

  uint16_t port_{8080};
  std::string key_;
  uint32_t resend_ms_{2000};
  uint32_t stale_ms_{180000};

  usb_host_client_handle_t client_{nullptr};
  usb_device_handle_t dev_{nullptr};
  usb_transfer_t *bulk_{nullptr};
  usb_transfer_t *ctrl_{nullptr};
  volatile bool done_{false};
  bool gone_{false};
  bool claimed_{false};
  uint8_t new_address_{0};
  uint32_t switch_at_{0};
  uint32_t off_at_{0};

  std::atomic<bool> ready_{false};
  std::atomic<uint32_t> losses_{0};
  std::atomic<uint32_t> sent_{0};
  uint32_t connected_at_{0};
  uint32_t last_send_{0};
  uint32_t sent_seq_{0};
  bool sent_stale_{false};

  SemaphoreHandle_t lock_{nullptr};
  uint8_t *front_{nullptr};
  uint8_t *back_{nullptr};
  size_t front_len_{0};
  std::atomic<uint32_t> seq_{0};
  std::atomic<uint32_t> image_at_{0};
  httpd_handle_t http_{nullptr};
};

}  // namespace samsung_spf
}  // namespace esphome
