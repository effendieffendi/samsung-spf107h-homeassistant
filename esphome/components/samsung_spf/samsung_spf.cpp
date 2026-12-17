#include "samsung_spf.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <utility>
#include "esp_heap_caps.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "esphome/core/log.h"
#include "obraz_startowy.h"

namespace esphome {
namespace samsung_spf {

static const char *const TAG = "samsung_spf";
static constexpr uint16_t VID = 0x04E8;
static constexpr uint16_t PID_STORAGE = 0x2035;
static constexpr uint16_t PID_MONITOR = 0x2036;
static constexpr uint8_t EP_OUT = 0x02;
static constexpr size_t SETUP = sizeof(usb_setup_packet_t);
static constexpr size_t CTRL_MAX = 254;

static uint32_t now_ms() { return (uint32_t) (esp_timer_get_time() / 1000); }

// ------------------------------------------------------------------ start

void SamsungSPF::setup() {
  this->lock_ = xSemaphoreCreateMutex();
  // PSRAM, jesli jest; inaczej pamiec wewnetrzna
  for (uint8_t **buffer : {&this->front_, &this->back_}) {
    *buffer = (uint8_t *) heap_caps_malloc(MAX_JPEG, MALLOC_CAP_SPIRAM);
    if (*buffer == nullptr)
      *buffer = (uint8_t *) heap_caps_malloc(MAX_JPEG, MALLOC_CAP_8BIT);
  }
  if (this->lock_ == nullptr || this->front_ == nullptr || this->back_ == nullptr) {
    ESP_LOGE(TAG, "Za malo pamieci na bufory obrazu");
    this->mark_failed();
    return;
  }
  if (!this->start_usb_() || !this->start_http_())
    this->mark_failed();
}

void SamsungSPF::dump_config() {
  ESP_LOGCONFIG(TAG, "Samsung SPF-107H:");
  ESP_LOGCONFIG(TAG, "  Port HTTP: %u", this->port_);
  ESP_LOGCONFIG(TAG, "  Klucz: %s", this->key_.empty() ? "brak" : "ustawiony");
  ESP_LOGCONFIG(TAG, "  Powtarzanie obrazu: %u ms", (unsigned) this->resend_ms_);
}

bool SamsungSPF::is_fresh() const { return this->seq_ != 0 && now_ms() - this->image_at_ < this->stale_ms_; }

bool SamsungSPF::start_usb_() {
  usb_host_config_t host = {};
  host.intr_flags = ESP_INTR_FLAG_LEVEL1;
  esp_err_t err = usb_host_install(&host);
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "usb_host_install: %s", esp_err_to_name(err));
    return false;
  }
  usb_host_client_config_t client = {};
  client.max_num_event_msg = 8;
  client.async.client_event_callback = on_client_event_;
  client.async.callback_arg = this;
  if ((err = usb_host_client_register(&client, &this->client_)) != ESP_OK ||
      (err = usb_host_transfer_alloc(CHUNK, 0, &this->bulk_)) != ESP_OK ||
      (err = usb_host_transfer_alloc(SETUP + CTRL_MAX, 0, &this->ctrl_)) != ESP_OK) {
    ESP_LOGE(TAG, "USB: %s", esp_err_to_name(err));
    return false;
  }
  for (auto *t : {this->bulk_, this->ctrl_}) {
    t->callback = on_transfer_;
    t->context = this;
  }
  return xTaskCreate(daemon_task_, "spf_usb", 4096, nullptr, 6, nullptr) == pdPASS &&
         xTaskCreate(frame_task_, "spf_ramka", 5120, this, 5, nullptr) == pdPASS;
}

void SamsungSPF::daemon_task_(void *) {
  while (true) {
    uint32_t flags = 0;
    usb_host_lib_handle_events(portMAX_DELAY, &flags);
    if (flags & USB_HOST_LIB_EVENT_FLAGS_NO_CLIENTS)
      usb_host_device_free_all();
  }
}

void SamsungSPF::frame_task_(void *arg) {
  while (true)
    static_cast<SamsungSPF *>(arg)->step();
}

// -------------------------------------------------------------------- USB

void SamsungSPF::on_client_event_(const usb_host_client_event_msg_t *msg, void *arg) {
  auto *self = static_cast<SamsungSPF *>(arg);
  if (msg->event == USB_HOST_CLIENT_EVENT_NEW_DEV) {
    self->new_address_ = msg->new_dev.address;
  } else if (msg->event == USB_HOST_CLIENT_EVENT_DEV_GONE && msg->dev_gone.dev_hdl == self->dev_) {
    self->gone_ = true;
  }
}

void SamsungSPF::on_transfer_(usb_transfer_t *t) { static_cast<SamsungSPF *>(t->context)->done_ = true; }

// Wysyla transfer i czeka na wynik; zdarzenia klienta obsluguje to samo zadanie.
bool SamsungSPF::transfer_(usb_transfer_t *t, bool control, uint32_t timeout_ms) {
  t->device_handle = this->dev_;
  this->done_ = false;
  esp_err_t err = control ? usb_host_transfer_submit_control(this->client_, t) : usb_host_transfer_submit(t);
  if (err != ESP_OK) {
    ESP_LOGW(TAG, "Transfer odrzucony: %s", esp_err_to_name(err));
    return false;
  }
  const uint32_t start = now_ms();
  while (!this->done_ && now_ms() - start < timeout_ms)
    usb_host_client_handle_events(this->client_, pdMS_TO_TICKS(20));
  if (!this->done_) {
    ESP_LOGW(TAG, "Transfer przekroczyl czas");
    if (!control && !this->gone_) {
      usb_host_endpoint_halt(this->dev_, EP_OUT);
      usb_host_endpoint_flush(this->dev_, EP_OUT);
    } else if (control && !this->gone_) {
      this->port_off_();  // przerywa zawieszony transfer sterujacy
    }
    const uint32_t stop = now_ms();
    while (!this->done_ && now_ms() - stop < 2000)
      usb_host_client_handle_events(this->client_, pdMS_TO_TICKS(20));
    if (!this->done_) {
      // bufora w uzyciu nie wolno ruszyc, zostaje czysty start
      ESP_LOGE(TAG, "Kontroler USB nie oddal transferu, restart");
      esp_restart();
    }
    return false;
  }
  if (t->status != USB_TRANSFER_STATUS_COMPLETED) {
    ESP_LOGW(TAG, "Blad transferu USB, status %d", (int) t->status);
    return false;
  }
  return control || t->actual_num_bytes == t->num_bytes;
}

// Zwraca liczbe odebranych bajtow albo -1.
int SamsungSPF::control_in_(uint8_t type, uint8_t request, uint16_t value, uint16_t index, uint16_t length,
                            uint32_t timeout_ms) {
  auto *setup = reinterpret_cast<usb_setup_packet_t *>(this->ctrl_->data_buffer);
  setup->bmRequestType = type;
  setup->bRequest = request;
  setup->wValue = value;
  setup->wIndex = index;
  setup->wLength = length;
  this->ctrl_->bEndpointAddress = 0;
  this->ctrl_->num_bytes = SETUP + length;
  if (!this->transfer_(this->ctrl_, true, timeout_ms))
    return -1;
  return this->ctrl_->actual_num_bytes - (int) SETUP;
}

bool SamsungSPF::find_endpoint_() {
  const usb_config_desc_t *config = nullptr;
  if (usb_host_get_active_config_descriptor(this->dev_, &config) != ESP_OK || config == nullptr)
    return false;
  const uint8_t *p = reinterpret_cast<const uint8_t *>(config);
  const uint8_t *end = p + config->wTotalLength;
  bool interface_zero = false;
  while (end - p >= 2 && p[0] >= 2 && p[0] <= end - p) {
    if (p[1] == USB_B_DESCRIPTOR_TYPE_INTERFACE && p[0] >= 9)
      interface_zero = p[2] == 0 && p[3] == 0;
    if (interface_zero && p[1] == USB_B_DESCRIPTOR_TYPE_ENDPOINT && p[0] >= 7 && p[2] == EP_OUT && (p[3] & 3) == 2)
      return true;
    p += p[0];
  }
  return false;
}

void SamsungSPF::open_(uint8_t address) {
  if (usb_host_device_open(this->client_, address, &this->dev_) != ESP_OK) {
    this->dev_ = nullptr;
    return;
  }
  this->gone_ = false;
  const usb_device_desc_t *desc = nullptr;
  usb_host_get_device_descriptor(this->dev_, &desc);
  if (desc == nullptr) {
    this->close_();
    return;
  }
  ESP_LOGI(TAG, "Urzadzenie USB %04x:%04x", desc->idVendor, desc->idProduct);

  if (desc->idVendor == VID && desc->idProduct == PID_STORAGE) {
    ESP_LOGI(TAG, "Ramka w trybie Mass Storage, przelaczam na Mini Monitor");
    this->control_in_(0x80, 0x06, 0x00FE, 0x00FE, CTRL_MAX, 1000);  // ramka zwykle znika bez odpowiedzi
    this->switch_at_ = std::max<uint32_t>(now_ms(), 1);
    this->close_();
    return;
  }
  if (desc->idVendor != VID || desc->idProduct != PID_MONITOR) {
    ESP_LOGW(TAG, "To nie jest SPF-107H, pomijam");
    this->close_();
    return;
  }
  this->switch_at_ = 0;
  if (!this->find_endpoint_() || usb_host_interface_claim(this->client_, this->dev_, 0, 0) != ESP_OK) {
    ESP_LOGE(TAG, "Brak interfejsu 0 z endpointem 0x02");
    this->recover_();
    return;
  }
  this->claimed_ = true;

  const uint8_t *data = this->ctrl_->data_buffer + SETUP;
  if (this->control_in_(0xC0, 0x04, 0, 0, 1, 1000) < 1) {
    this->recover_();
    return;
  }
  const uint8_t lock = data[0];
  if (this->control_in_(0xC0, 0x01, 0, 0, 2, 1000) < 2) {
    this->recover_();
    return;
  }
  ESP_LOGI(TAG, "Ramka polaczona, 0x04 -> %02x, 0x01 -> %02x%02x", lock, data[0], data[1]);
  this->connected_at_ = now_ms();
  this->sent_ = 0;
  this->ready_ = true;
}

void SamsungSPF::close_() {
  if (this->ready_) {
    this->ready_ = false;
    this->losses_++;
    ESP_LOGW(TAG, "LINK LOST po %.1f s, wyslano %u obrazow", (now_ms() - this->connected_at_) / 1000.0f,
             (unsigned) this->sent_.load());
  }
  if (this->dev_ != nullptr) {
    if (this->claimed_)
      usb_host_interface_release(this->client_, this->dev_, 0);
    usb_host_device_close(this->client_, this->dev_);
  }
  this->claimed_ = false;
  this->gone_ = false;
  this->dev_ = nullptr;
}

// Po nieudanym transferze ramka moze czekac na reszte obrazu, wiec zaczynamy od nowa.
void SamsungSPF::recover_() {
  this->close_();
  this->switch_at_ = 0;
  this->port_off_();
}

// Wylacza port USB; step() wlaczy go po sekundzie i ramka polaczy sie od nowa.
void SamsungSPF::port_off_() {
  usb_host_lib_set_root_port_power(false);  // blad oznacza, ze port jest juz wylaczony
  this->off_at_ = std::max<uint32_t>(now_ms(), 1);
}

bool SamsungSPF::send_(const uint8_t *jpeg, size_t length) {
  const uint32_t total = length + 14;
  const uint8_t header[12] = {0xA5, 0x5A, 0x18, 0x04, (uint8_t) total, (uint8_t) (total >> 8), (uint8_t) (total >> 16),
                              (uint8_t) (total >> 24), 0x48, 0, 0, 0};
  for (size_t offset = 0; offset < BLOCK; offset += CHUNK) {
    uint8_t *out = this->bulk_->data_buffer;
    memset(out, 0, CHUNK);
    size_t pos = 0;
    if (offset == 0) {
      memcpy(out, header, sizeof(header));
      pos = sizeof(header);
    }
    const size_t from = offset + pos - sizeof(header);  // pozycja w JPEG
    if (from < length) {
      const size_t count = std::min(CHUNK - pos, length - from);
      memcpy(out + pos, jpeg + from, count);
    }
    const size_t trailer = sizeof(header) + length;  // FF 00 zaraz za JPEG
    if (trailer >= offset && trailer < offset + CHUNK)
      out[trailer - offset] = 0xFF;
    this->bulk_->bEndpointAddress = EP_OUT;
    this->bulk_->num_bytes = CHUNK;
    if (!this->transfer_(this->bulk_, false, 5000))
      return false;
  }
  return this->control_in_(0xC0, 0x01, 0, 0, 2, 1000) == 2;
}

void SamsungSPF::step() {
  usb_host_client_handle_events(this->client_, pdMS_TO_TICKS(50));
  if (this->dev_ != nullptr && this->gone_)
    this->close_();
  if (this->off_at_ != 0) {
    if (now_ms() - this->off_at_ < 1000)
      return;
    if (usb_host_lib_set_root_port_power(true) == ESP_OK || now_ms() - this->off_at_ > 5000)
      this->off_at_ = 0;  // przy bledzie ponawiamy jeszcze przez kilka sekund
    this->new_address_ = 0;
    return;
  }
  if (this->dev_ == nullptr && this->new_address_ != 0) {
    const uint8_t address = this->new_address_;
    this->new_address_ = 0;
    this->open_(address);
  }
  if (this->switch_at_ != 0 && now_ms() - this->switch_at_ > 15000) {
    ESP_LOGW(TAG, "Ramka nie wrocila jako Mini Monitor, ponawiam");
    this->recover_();
  }
  if (!this->ready_)
    return;

  const bool stale = !this->is_fresh();
  const bool changed = stale != this->sent_stale_ || (!stale && this->seq_ != this->sent_seq_);
  if (this->sent_ != 0 && !changed && now_ms() - this->last_send_ < this->resend_ms_)
    return;

  bool ok;
  if (stale) {
    ok = this->send_(OBRAZ_STARTOWY, sizeof(OBRAZ_STARTOWY));
  } else {
    xSemaphoreTake(this->lock_, portMAX_DELAY);
    this->sent_seq_ = this->seq_;
    ok = this->send_(this->front_, this->front_len_);
    xSemaphoreGive(this->lock_);
  }
  if (!ok) {
    if (this->gone_) {
      this->close_();
    } else {
      this->recover_();
    }
    return;
  }
  this->sent_stale_ = stale;
  this->last_send_ = now_ms();
  if (this->sent_++ == 0)
    ESP_LOGI(TAG, "Ramka przyjela pierwszy obraz");
}

// ------------------------------------------------------------------- HTTP

bool SamsungSPF::start_http_() {
  httpd_config_t config = HTTPD_DEFAULT_CONFIG();
  config.server_port = this->port_;
  config.ctrl_port = this->port_;  // UDP, nie koliduje z TCP
  config.max_open_sockets = 2;
  config.backlog_conn = 2;
  config.lru_purge_enable = true;
  config.stack_size = 5120;
  esp_err_t err = httpd_start(&this->http_, &config);
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "httpd_start: %s", esp_err_to_name(err));
    return false;
  }
  httpd_uri_t image = {};
  image.uri = "/obraz";
  image.method = HTTP_POST;
  image.handler = http_image_;
  image.user_ctx = this;
  httpd_uri_t status = {};
  status.uri = "/status";
  status.method = HTTP_GET;
  status.handler = http_status_;
  status.user_ctx = this;
  return httpd_register_uri_handler(this->http_, &image) == ESP_OK &&
         httpd_register_uri_handler(this->http_, &status) == ESP_OK;
}

esp_err_t SamsungSPF::http_image_(httpd_req_t *req) {
  auto *self = static_cast<SamsungSPF *>(req->user_ctx);
  if (!self->key_.empty()) {
    char key[65] = {};
    if (httpd_req_get_hdr_value_str(req, "X-Klucz", key, sizeof(key)) != ESP_OK || self->key_ != key) {
      httpd_resp_send_err(req, HTTPD_403_FORBIDDEN, "zly klucz");
      return ESP_FAIL;
    }
  }
  const size_t length = req->content_len;
  if (length < 4 || length > MAX_JPEG) {
    httpd_resp_send_err(req, HTTPD_413_CONTENT_TOO_LARGE, "JPEG musi miec od 4 do 65522 bajtow");
    return ESP_FAIL;
  }
  size_t have = 0;
  int timeouts = 0;
  while (have < length) {
    const int got = httpd_req_recv(req, (char *) self->back_ + have, length - have);
    if (got == HTTPD_SOCK_ERR_TIMEOUT && ++timeouts < 3)
      continue;
    if (got <= 0)
      return ESP_FAIL;  // zamyka polaczenie, stary obraz zostaje
    have += got;
  }
  const uint8_t *b = self->back_;
  if (b[0] != 0xFF || b[1] != 0xD8 || b[length - 2] != 0xFF || b[length - 1] != 0xD9) {
    httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "to nie jest pelny JPEG");
    return ESP_FAIL;
  }
  xSemaphoreTake(self->lock_, portMAX_DELAY);
  std::swap(self->front_, self->back_);
  self->front_len_ = length;
  self->image_at_ = now_ms();
  self->seq_++;
  xSemaphoreGive(self->lock_);
  return http_status_(req);
}

esp_err_t SamsungSPF::http_status_(httpd_req_t *req) {
  auto *self = static_cast<SamsungSPF *>(req->user_ctx);
  char text[160];
  const bool ready = self->ready_;
  snprintf(text, sizeof(text), "{\"ramka\":%s,\"wyslano\":%u,\"polaczona_s\":%u,\"rozlaczenia\":%u,\"odebrano\":%u}\n",
           ready ? "true" : "false", (unsigned) self->sent_.load(),
           ready ? (unsigned) ((now_ms() - self->connected_at_) / 1000) : 0, (unsigned) self->losses_.load(),
           (unsigned) self->seq_.load());
  httpd_resp_set_type(req, "application/json");
  return httpd_resp_sendstr(req, text);
}

}  // namespace samsung_spf
}  // namespace esphome
