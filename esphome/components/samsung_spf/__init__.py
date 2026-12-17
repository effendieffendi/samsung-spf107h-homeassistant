"""Ramka Samsung SPF-107H jako ekran sieciowy (ESP32-S3, USB host)."""

import esphome.codegen as cg
from esphome.components import esp32, socket
import esphome.config_validation as cv
from esphome.const import CONF_ID, CONF_KEY, CONF_PORT

DEPENDENCIES = ["esp32", "network"]

CONF_RESEND = "resend_interval"
CONF_STALE = "stale_after"

samsung_spf_ns = cg.esphome_ns.namespace("samsung_spf")
SamsungSPF = samsung_spf_ns.class_("SamsungSPF", cg.Component)


def _sockets(config):
    socket.consume_sockets(2, "samsung_spf")(config)
    socket.consume_sockets(1, "samsung_spf", socket.SocketType.TCP_LISTEN)(config)
    socket.consume_sockets(2, "samsung_spf", socket.SocketType.UDP)(config)
    return config


CONFIG_SCHEMA = cv.All(
    cv.Schema(
        {
            cv.GenerateID(): cv.declare_id(SamsungSPF),
            cv.Optional(CONF_PORT, default=8080): cv.port,
            cv.Optional(CONF_KEY): cv.All(cv.string_strict, cv.Length(min=1, max=64)),
            cv.Optional(CONF_RESEND, default="2s"): cv.positive_time_period_milliseconds,
            cv.Optional(CONF_STALE, default="3min"): cv.positive_time_period_milliseconds,
        }
    ).extend(cv.COMPONENT_SCHEMA),
    esp32.only_on_variant(supported=[esp32.VARIANT_ESP32S3]),
    _sockets,
)


async def to_code(config):
    var = cg.new_Pvariable(config[CONF_ID])
    await cg.register_component(var, config)
    cg.add(var.set_port(config[CONF_PORT]))
    if CONF_KEY in config:
        cg.add(var.set_key(config[CONF_KEY]))
    cg.add(var.set_resend_ms(config[CONF_RESEND]))
    cg.add(var.set_stale_ms(config[CONF_STALE]))

    esp32.include_builtin_idf_component("esp_http_server")
    if esp32.idf_version() >= cv.Version(6, 0, 0):
        esp32.add_idf_component(name="espressif/usb", ref="1.6.1")
    else:
        esp32.include_builtin_idf_component("usb")
    esp32.add_idf_sdkconfig_option("CONFIG_USB_HOST_CONTROL_TRANSFER_MAX_SIZE", 1024)
