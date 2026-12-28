// Sends an OetDevice's readings over an ESP32's Bluetooth Low Energy, with the BLE library that comes with the ESP32 boards.
// One app at a time, and no pairing: anyone nearby can read the samples.
#pragma once
#include "OpenEngineTelemetry.h"

#if !defined(ESP32)
#error "OetBle.h needs an ESP32 with Bluetooth Low Energy."
#endif
#include <esp_arduino_version.h>
// Version 4 of the ESP32 boards has a new BLE library, and versions 2 and 3 share the one before it.
#if ESP_ARDUINO_VERSION_MAJOR >= 4
#include <BLE.h>
#else
#include <BLEDevice.h>
#include <BLEServer.h>
#include <BLEUtils.h>
#if !defined(CONFIG_NIMBLE_ENABLED)
#include <BLE2902.h>
#endif
#endif

class OetBle
#if ESP_ARDUINO_VERSION_MAJOR < 4
    : private BLEServerCallbacks,
      private BLECharacteristicCallbacks
#endif
{
 public:
  explicit OetBle(const OetDevice &device) : packer_(device) {}

  /** After the device's begin(). `name` is what a phone lists; keep it to 29 bytes. False when Bluetooth couldn't start. */
  bool begin(const char *name) {
    packer_.begin();
    return start(name);
  }

  bool connected() const { return connected_; }

  /** Answers an app's questions, a packet each time. Call it in loop(), from the same task as sample(). */
  void poll(uint32_t nowMs) {
    if (!connected_) {
      packer_.reset();
      // The radio needs a moment after a phone leaves before it can be found again.
      if (left_ && nowMs - leftMs_ > 200) {
        left_ = false;
        advertise();
      }
      return;
    }
    uint8_t taken[sizeof command_];
    portENTER_CRITICAL(&lock_);
    const size_t length = commandLength_;
    memcpy(taken, command_, length);
    commandLength_ = 0;
    portEXIT_CRITICAL(&lock_);
    if (length) packer_.command(taken, length);
    // A pause between packets, so that a slow link isn't flooded. An app asks again for any part it misses.
    if (nowMs - answeredMs_ < 10) return;
    uint8_t packet[kMost];
    const size_t n = packer_.answer(packet, room());
    if (!n) return;
    if (notify(control_, packet, n)) packer_.answered();
    answeredMs_ = nowMs;
  }

  /** One sample, as OetWriter::sample(). Call it for every sample, connected or not. False when it wasn't sent. */
  template <typename... Readings>
  bool sample(uint8_t streamId, uint32_t ms, Readings... readings) {
    const double values[] = {static_cast<double>(readings)...};
    return sampleArray(streamId, ms, values, sizeof...(readings));
  }
  bool sampleArray(uint8_t streamId, uint32_t ms, const double *values, size_t count) {
    uint8_t packet[kMost];
    const size_t n = packer_.frame(streamId, ms, values, count, packet, connected_ ? room() : 0);
    return n && notify(live_, packet, n);
  }

 private:
  static const uint16_t kMost = 244;

  /** The bytes a notification can carry on this connection. 20 until the phone agrees to more. */
  size_t room() {
    const int most = static_cast<int>(mtu()) - 3;
    return most < 20 ? 20 : most > kMost ? kMost : most;
  }

  // The three below run in the radio's own task.
  void joined() {
    portENTER_CRITICAL(&lock_);
    commandLength_ = 0;
    portEXIT_CRITICAL(&lock_);
    connected_ = true;
  }
  void parted() {
    leftMs_ = millis();
    left_ = true;
    connected_ = false;
  }
  void asked(const uint8_t *bytes, size_t length) {
    portENTER_CRITICAL(&lock_);
    // Longer than a command is a mistake; keep enough of it for the packer to say so.
    commandLength_ = length < sizeof command_ ? length : sizeof command_;
    memcpy(command_, bytes, commandLength_);
    portEXIT_CRITICAL(&lock_);
  }

#if ESP_ARDUINO_VERSION_MAJOR >= 4
  bool start(const char *name) {
    if (!BLE.begin(name)) return false;
    BLE.setMTU(kMost + 3);
    server_ = BLE.createServer();
    if (!server_) return false;
    server_.advertiseOnDisconnect(false);
    server_.onConnect([this](BLEServer &, const BLEConnInfo &c) {
      connection_ = c.getHandle();
      joined();
    });
    server_.onDisconnect([this](BLEServer &, const BLEConnInfo &, uint8_t) { parted(); });
    BLEService service = server_.createService(BLEUUID(OET_SERVICE_UUID));
    if (!service) return false;
    control_ = service.createCharacteristic(BLEUUID(OET_CONTROL_UUID), BLEProperty::Write | BLEProperty::Notify, BLEPermission::WriteOpen);
    live_ = service.createCharacteristic(BLEUUID(OET_LIVE_UUID), BLEProperty::Notify, BLEPermission::None);
    if (!control_ || !live_) return false;
    control_.onWrite([this](BLECharacteristic &c, const BLEConnInfo &) {
      size_t length = 0;
      const uint8_t *bytes = c.getValue(&length);
      asked(bytes, length);
    });
    if (!server_.start()) return false;
    BLEAdvertising advertising = BLE.getAdvertising();
    advertising.addServiceUUID(BLEUUID(OET_SERVICE_UUID));
    advertising.setScanResponse(true);
    return static_cast<bool>(advertising.start());
  }
  void advertise() { BLE.startAdvertising(); }
  uint16_t mtu() { return server_.getPeerMTU(connection_); }
  bool notify(BLECharacteristic &to, const uint8_t *bytes, size_t length) { return static_cast<bool>(to.notify(connection_, bytes, length)); }

  BLEServer server_;
  BLECharacteristic control_, live_;
  volatile uint16_t connection_ = 0;
#else
  bool start(const char *name) {
    BLEDevice::init(name);
    BLEDevice::setMTU(kMost + 3);
    server_ = BLEDevice::createServer();
    server_->setCallbacks(this);
    BLEService *service = server_->createService(OET_SERVICE_UUID);
    control_ = service->createCharacteristic(OET_CONTROL_UUID, BLECharacteristic::PROPERTY_WRITE | BLECharacteristic::PROPERTY_NOTIFY);
    live_ = service->createCharacteristic(OET_LIVE_UUID, BLECharacteristic::PROPERTY_NOTIFY);
#if !defined(CONFIG_NIMBLE_ENABLED)
    // How an app turns notifications on. NimBLE adds it by itself.
    control_->addDescriptor(new BLE2902());
    live_->addDescriptor(new BLE2902());
#endif
    control_->setCallbacks(this);
    service->start();
    BLEAdvertising *advertising = BLEDevice::getAdvertising();
    advertising->addServiceUUID(OET_SERVICE_UUID);
    advertising->setScanResponse(true);
    BLEDevice::startAdvertising();
    return true;
  }
  void advertise() { BLEDevice::startAdvertising(); }
  uint16_t mtu() { return server_->getPeerMTU(server_->getConnId()); }
  bool notify(BLECharacteristic *to, uint8_t *bytes, size_t length) {
    to->setValue(bytes, length);
    to->notify();
    return true;
  }
  void onConnect(BLEServer *) override { joined(); }
  void onDisconnect(BLEServer *) override { parted(); }
  void onWrite(BLECharacteristic *c) override { asked(c->getData(), c->getLength()); }

  BLEServer *server_ = nullptr;
  BLECharacteristic *control_ = nullptr, *live_ = nullptr;
#endif

  OetPacker packer_;
  portMUX_TYPE lock_ = portMUX_INITIALIZER_UNLOCKED;
  uint8_t command_[10] = {};
  size_t commandLength_ = 0;
  uint32_t answeredMs_ = 0;
  volatile uint32_t leftMs_ = 0;
  volatile bool connected_ = false, left_ = false;
};
