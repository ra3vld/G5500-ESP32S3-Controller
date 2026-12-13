#include "wifi_access.hpp"
// G5500 Fork; original by UA1CFM. GPL-3.0.
#include "network.hpp"
#include "mqtt_service.hpp"
#include "network_addresses.hpp"
#include "wifi_memory.hpp"
#include "tcp_memory.hpp"
#include <tcp_peer.hpp>
#include "runtime_metrics.hpp"
#include "network_snapshot.hpp"
#include "crowpanel_board.hpp"
#include <esp_app_desc.h>
#include <esp_system.h>
#include <hal/uart_types.h>
#include <driver/uart.h>
#include <cstdio>
#include "write_budget.hpp"
#include <cerrno>
#include <new>
namespace forkrot {
using namespace board;
size_t Network::uartWrite(const uint8_t *data,size_t size) {
  if (rotatorIspActive()) return 0;
  if(MODBUS_RTU_SUPPORT && modbus_ && runtime_.modbus.pc)return 0;
  if(RS485_SUPPORT && rs485Reply_)return rs485Reply_->write(data,size);
  // Streaming API/diagnostics must wait behind complete GS-232 replies.
  if(!uartReply_.empty())return 0;
  const int available=Serial0.availableForWrite();
  return available>0?Serial0.write(data,std::min(size,size_t(available))):0;
}
void Network::serviceUartTx() {
  if (rotatorIspActive()) return;
  if(runtime_.controller.hardware.pins.uartTx<0 || (MODBUS_RTU_SUPPORT && modbus_ && runtime_.modbus.pc))return;
  const int available=Serial0.availableForWrite();
  const size_t capacity=available>0?size_t(available):0;
  const auto write=[](const uint8_t *p,size_t n) { return Serial0.write(p,n); };
  if(RS485_SUPPORT && rs485Reply_)rs485Reply_->service(millis(),capacity,write);
  else uartReply_.service(capacity,write);
}
void Network::serviceHeapDiagnostics() {
  heapDiagnostics_.service(millis(),
      [this](uint8_t page, char *reply, size_t capacity) {
        return formatHeapDiagnostics(page, reply, capacity);
      }, [this](DiagnosticStream::Port port, const char *data, size_t size) -> size_t {
        if (port == DiagnosticStream::Port::Bluetooth)
          return bluetooth_.send(std::string_view(data, size)) ? size : 0;
#if FORK_NATIVE_USB
        if(port==DiagnosticStream::Port::NativeUsb)return diagnostics_.nativeWrite(reinterpret_cast<const uint8_t *>(data),size);
#endif
        if(runtime_.controller.hardware.pins.uartTx<0 || (MODBUS_RTU_SUPPORT && modbus_&&runtime_.modbus.pc)) return 0;
        const int available = Serial0.availableForWrite();
        if (available <= 0) return 0;
        const size_t count = size_t(available) < size ? size_t(available) : size;
        return uartWrite(reinterpret_cast<const uint8_t *>(data), count);
      });
}
void Network::reportAllocationFailures() {
  // Called after outputs are stopped and the recovery reserve is released.
  // Emit the captured caller before the automatic reboot clears RAM. This
  // path uses fixed buffers and never sends diagnostics onto a Modbus bus.
#if !FORK_NATIVE_USB
  if (rotatorIspActive()) return;
  if(runtime_.controller.hardware.pins.uartTx<0 || (MODBUS_RTU_SUPPORT && modbus_&&runtime_.modbus.pc))return;
#endif
  static constexpr uint8_t newline[]={'\r','\n'};
#if FORK_NATIVE_USB
  diagnostics_.nativeWrite(newline,sizeof newline);
#else
  // Outputs are already stopped. Preserve the final fault report even if
  // ordinary replies filled the FIFO before recovery; this path may wait.
  while(!uartReply_.empty())uartReply_.service(256,[](const uint8_t *p,size_t n){return Serial0.write(p,n);});
  const auto faultWrite=[this](const uint8_t *p,size_t n) {
    return RS485_SUPPORT && rs485Reply_?rs485Reply_->write(p,n):Serial0.write(p,n);
  };
  faultWrite(newline,sizeof newline);
#endif
  char line[256];
  for(uint8_t page=7;page<=8;++page) {
    const int size=formatHeapDiagnostics(page,line,sizeof line);
    if(size<=0)continue;
    const auto count=std::min(size_t(size),sizeof line-1);
#if FORK_NATIVE_USB
    diagnostics_.nativeWrite(reinterpret_cast<const uint8_t *>(line),count);
#else
    faultWrite(reinterpret_cast<const uint8_t *>(line),count);
#endif
  }
#if !FORK_NATIVE_USB
  Serial0.flush();
#endif
}
int Network::formatHeapDiagnostics(uint8_t page, char *reply, size_t capacity) {
  switch (page) {
  case 0: {
    char elf[13];
    const auto *app = esp_app_get_description();
    for (unsigned i = 0; i < 6; ++i)
      std::snprintf(elf + i * 2, sizeof elf - i * 2, "%02x", unsigned(app->app_elf_sha256[i]));
    return std::snprintf(reply, capacity,
        "HEAP free=%lu min=%lu max=%lu beforeBT=%lu afterBT=%lu afterAP=%lu afterWiFi=%lu setup=%lu elf=%s\r\n",
        static_cast<unsigned long>(heapFreeBytes()), static_cast<unsigned long>(heapMinBytes()),
        static_cast<unsigned long>(heapMaxBlockBytes()), static_cast<unsigned long>(heapBeforeBt_),
        static_cast<unsigned long>(heapAfterBt_), static_cast<unsigned long>(heapAfterAp_),
        static_cast<unsigned long>(heapAfterWifi_), static_cast<unsigned long>(heapAfterSetup_), elf);
  }
  case 1:
    return std::snprintf(reply, capacity,
        "WIFI status=%d savedSSID=%s NVS=%s BTready=%s BTclient=%s BTlink=%s profile=%s\r\n",
        networkStatusSnapshot().wifiStatus, credentials_.wifiSsid.length() ? "yes" : "no",
        diagnostics_.wifiCredentialsReadOk() ? "OK" : "unavailable",
        btReady_ ? "yes" : "no", bluetooth_.connected() ? "yes" : "no",
        bluetooth_.linkConnected() ? "yes" : "no",
        compactWifi_ ? "compact" : bufferedWifi_ ? (FORK_CLASSIC_ESP32 ? "controller" : "buffered") : "standard");
  case 2: {
    const auto radio=networkStatusSnapshot();
    const IPAddress ap(radio.apIp),sta(radio.staIp);
    return std::snprintf(reply, capacity, "IP ap=%u.%u.%u.%u sta=%u.%u.%u.%u rssi=%d\r\n",
        unsigned(ap[0]), unsigned(ap[1]), unsigned(ap[2]), unsigned(ap[3]),
        unsigned(sta[0]), unsigned(sta[1]), unsigned(sta[2]), unsigned(sta[3]), radio.rssi);
  }
  case 3:
    return std::snprintf(reply, capacity,
        "HTTP accepted=%lu rxFailures=%lu rejected=%lu txFailures=%lu cause=%s errno=%d bytes=%lu/%lu requests=%lu\r\n",
        static_cast<unsigned long>(http_.accepted),
        static_cast<unsigned long>(http_.readFailures), static_cast<unsigned long>(http_.rejected),
        static_cast<unsigned long>(http_.writeFailures), http_.writeCause, http_.writeErrno,
        static_cast<unsigned long>(http_.writeBytes), static_cast<unsigned long>(http_.writeSize),
        static_cast<unsigned long>(http_.requests));
  case 4: {
    const auto tcp = networkTcpSnapshot();
    return std::snprintf(reply, capacity, "TCP stats=%s active=%u closing=%u timewait=%u pcbBytes=%u livePeers=%u unsent=%lu unacked=%lu buf=%lu wnd=%lu cwnd=%lu retry=%u ageMs=%lu\r\n",
        tcp.available ? "OK" : "unavailable", unsigned(tcp.active), unsigned(tcp.closing),
        unsigned(tcp.timewait), unsigned(tcp.pcbBytes),unsigned(tcp.livePeers),
        static_cast<unsigned long>(tcp.liveUnsent),static_cast<unsigned long>(tcp.liveUnacked),
        static_cast<unsigned long>(tcp.liveBuffer),static_cast<unsigned long>(tcp.liveWindow),
        static_cast<unsigned long>(tcp.liveCwnd),unsigned(tcp.liveRetries),static_cast<unsigned long>(networkSnapshotAgeMs()));
  }
  case 5: {
    const auto radio=networkStatusSnapshot();const auto mode=radio.wifiMode;
    return std::snprintf(reply, capacity, "WIFI runtimeMode=%s apClients=%u apPolicy=%s ethLink=%s ethIp=%s\r\n",
                         mode == WIFI_STA      ? "STA"
                         : mode == WIFI_AP     ? "AP"
                         : mode == WIFI_AP_STA ? "AP+STA"
                                               : "OFF",
                         radio.apClients,
                         apAlwaysOn() ? "always" : "fallback",
                         radio.ethLink?"up":"down",IPAddress(radio.ethIp).toString().c_str());
  }
  case 6:
    return std::snprintf(reply, capacity,
        "RUNTIME allocHook=%s allocFailures=%lu maxFailed=%lu loopMaxUs=%lu loopsOver20ms=%lu stackMin=%lu btRxDropped=%lu limited=%u udpDrop=%lu tcpAbort=%lu\r\n",
        runtimeMetrics.hookReady ? "OK" : "unavailable",
        static_cast<unsigned long>(runtimeMetrics.allocationFailures.load()),
        static_cast<unsigned long>(runtimeMetrics.largestFailedAllocation.load()),
        static_cast<unsigned long>(runtimeMetrics.loopMaxUs),
        static_cast<unsigned long>(runtimeMetrics.loopsOver20ms),
        static_cast<unsigned long>(uxTaskGetStackHighWaterMark(nullptr)),
        static_cast<unsigned long>(bluetooth_.droppedCommands()), unsigned(networkLowMemory()),
        (unsigned long)udpDropped_,(unsigned long)tcpAborts_);
  case 7: case 8: {
    const unsigned index=page-7;
    const auto format=[&](const auto &f,bool previous,const uint8_t *sha) {
      char elf[13];for(unsigned i=0;i<6;++i)std::snprintf(elf+i*2,sizeof elf-i*2,"%02x",unsigned(sha[i]));
      return std::snprintf(reply,capacity,
          "%sOOM size=%lu caps=%lx free=%lu max=%lu task=%s fn=%s elf=%s pc=%08lx,%08lx,%08lx,%08lx,%08lx,%08lx,%08lx,%08lx\r\n",
          previous?"PREVIOUS ":"",(unsigned long)f.size,(unsigned long)f.caps,
          (unsigned long)f.freeBytes,(unsigned long)f.largestBlock,f.task,f.function,elf,
          (unsigned long)f.pc[0],(unsigned long)f.pc[1],(unsigned long)f.pc[2],(unsigned long)f.pc[3],
          (unsigned long)f.pc[4],(unsigned long)f.pc[5],(unsigned long)f.pc[6],(unsigned long)f.pc[7]);
    };
    const auto &failure=runtimeMetrics.failures[index];
    if(failure.ready())return format(failure,false,runtimeMetrics.elf);
    const auto &previous=runtimeMetrics.previousFailures[index];
    return allocationRecordValid(previous)?format(previous,true,previous.elf):0;
  }
  default: {
    constexpr uint32_t psramCaps = MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT;
    const auto total = heap_caps_get_total_size(psramCaps);
    return std::snprintf(reply, capacity, "PSRAM available=%s total=%lu free=%lu min=%lu max=%lu\r\n",
        total ? "yes" : "no", static_cast<unsigned long>(total),
        static_cast<unsigned long>(heap_caps_get_free_size(psramCaps)),
        static_cast<unsigned long>(heap_caps_get_minimum_free_size(psramCaps)),
        static_cast<unsigned long>(heap_caps_get_largest_free_block(psramCaps)));
  }
  }
}
void Network::sendReply(const String &s) {
#if FORK_NATIVE_USB
  if (gsReplyPort == GS_REPLY_NATIVE_USB) {
    diagnostics_.nativeWrite(reinterpret_cast<const uint8_t *>(s.c_str()),s.length());
    hardware_.flashTx();
    return;
  }
#endif
  if (gsReplyPort == GS_REPLY_BLUETOOTH) {
    if (!bluetooth_.send(s)) diagnostics_.dbgPrintln("[BT TX] dropped: disconnected or queue full");
    diagnostics_.dbgPrint("[BT TX] ");
    diagnostics_.dbgPrintln(s);
  } else {
    if(runtime_.controller.hardware.pins.uartTx>=0 && !rotatorIspActive()) {
      if(RS485_SUPPORT && rs485Reply_)uartWrite(reinterpret_cast<const uint8_t *>(s.c_str()),s.length());
      else {
        if(!uartReply_.push({s.c_str(),s.length()}))diagnostics_.dbgView("[UART TX] dropped: queue full",true);
        serviceUartTx();
      }
    }
    diagnostics_.dbgPstTx(s);
  }
  hardware_.flashTx();
}

void Network::processGs232Command(std::string_view input) {
  if(processCommandApi(input,uint8_t(gsReplyPort)))return;
  if(!runtime_.recovery)actions_.updatePosition();
  #if GS232_SUPPORT
  auto packet = runtime_.protocol.line(input, millis());
  if (packet.matched) {
    if (packet.result == forkrot::Result::Ok || packet.result == forkrot::Result::Pending) {
      runtime_.targetValid = true;
      runtime_.lastTargetRxMs = millis();
    }
    runtime_.controller.tick(millis());
    hardware_.applyOutputs();
    if (packet.result == Result::Deferred && deferReply(packet, uint8_t(gsReplyPort)))
      return;
    if (!packet.reply.empty()) {
      sendReply(packet.reply.c_str());
    }
    return;
  }

  #endif
  if (input == "H4") { heapDiagnostics_.start(gsReplyPort == GS_REPLY_NATIVE_USB ? DiagnosticStream::Port::NativeUsb : gsReplyPort == GS_REPLY_USB ? DiagnosticStream::Port::Usb : DiagnosticStream::Port::Bluetooth,millis());return; }
  #if GS232_SUPPORT
  if (input.size() > 32) return;
  String cmd(input.data(), input.size());
  cmd.trim();
  if (!cmd.length()) {
    return;
  }
  cmd.toUpperCase();
  hardware_.flashRx();

  // GS-232 azimuth operating range. This also defines the full-scale angle
  // captured by F in the GS232 2-POINT calibration mode.
  if (runtime_.hud.isHud() && (cmd == "P36" || cmd == "P45" || cmd == "O" || cmd == "F" || cmd == "O2" ||
                               cmd == "F2" || cmd.startsWith("SIM "))) {
    sendReply("?>\r\n");
    return;
  }
  if (cmd == "P36") {
    actions_.setGsAzMode(36);
    return;
  }
  if (cmd == "P45") {
    actions_.setGsAzMode(45);
    return;
  }

  // Standard GS-232 calibration commands.
  // O  = current AZ feedback becomes the active range start
  // F  = current AZ feedback becomes the active range end
  // O2 = current EL feedback becomes the active range start
  // F2 = current EL feedback becomes the active range end
  if (cmd == "O" || cmd == "O2" || cmd == "F" || cmd == "F2") {
    actions_.captureGs232Cal(cmd);
    return;
  }

  // Basic help response. Z is intentionally not implemented.
  if (cmd == "H") {
    sendReply("GS-232B: R L A C M S O F P36 P45\r\n");
    return;
  }
  if (cmd == "H2") {
    sendReply("GS-232B: U D E C2 W S O2 F2 B\r\n");
    return;
  }
  if (cmd == "H3") {
    sendReply(String("CAL=") + calibration_.calibrationModeName() + "\r\n");
    return;
  }
  if (cmd == "H4") {
    heapDiagnostics_.start(gsReplyPort == GS_REPLY_NATIVE_USB ? DiagnosticStream::Port::NativeUsb : gsReplyPort == GS_REPLY_USB ? DiagnosticStream::Port::Usb
                                                      : DiagnosticStream::Port::Bluetooth, millis());
    return;
  }
#if SELECTED_BOARD == BOARD_CROWPANEL_21
  if (runtime_.controller.hardware.simulation && gsReplyPort == GS_REPLY_NATIVE_USB && cmd.startsWith("SIM ")) {
    float az = 0, el = 0; char extra;
    const auto result = std::sscanf(cmd.c_str(), "SIM %f %f %c", &az, &el, &extra) == 2
        ? runtime_.controller.target({az, el, true, true}, false, millis()) : Result::Invalid;
    hardware_.controlRotator();
    sendReply(String("SIM ") + Controller::resultName(result) + "\r\n");
    return;
  }
#if DISPLAY_SUPPORT
  if (cmd == "H5") {
    const auto stats = crowpanel::displayStats();
    char reply[384];
    std::snprintf(reply, sizeof reply,
                  "CROW ms=%lu az=%.3f el=%.3f targetAz=%.3f targetEl=%.3f moving=%d sim=%d inv=%d vsync=%lu "
                  "frames=%lu waitMaxUs=%lu timeouts=%lu failed=%d restarts=%lu restartMask=%lu restartErrors=%lu "
                  "vsyncMinUs=%lu vsyncMaxUs=%lu\r\n",
                  (unsigned long)millis(), double(runtime_.controller.axes[0].current),
                  double(runtime_.controller.axes[1].current), double(runtime_.controller.axes[0].target),
                  double(runtime_.controller.axes[1].target), int(runtime_.controller.moving()),
                  int(!runtime_.hud.isHud() && runtime_.controller.hardware.simulation),
                  int(runtime_.loggerSettings.encoderInverted), (unsigned long)stats.vsyncs,
                  (unsigned long)stats.frames, (unsigned long)stats.waitMaxUs, (unsigned long)stats.timeouts,
                  int(stats.failed), (unsigned long)stats.restarts, (unsigned long)stats.restartBufferMask,
                  (unsigned long)stats.restartErrors, (unsigned long)stats.vsyncMinUs, (unsigned long)stats.vsyncMaxUs);
    sendReply(reply);
    return;
  }
#endif
#endif

#endif
}

void Network::handlePstRotatorSerial() {
  rotatorIsp_.service(millis());
  serviceUartTx();
#if FORK_NATIVE_USB
  static ApiLineBuffer usbReceiver;
  static uint32_t usbEpoch=0;
  if(usbEpoch!=runtime_.hud.selectionEpoch) {
    usbEpoch=runtime_.hud.selectionEpoch;usbReceiver.cancelPending();
    while(diagnostics_.nativeAvailable())usbReceiver.discard(char(diagnostics_.nativeRead()));
    usbReceiver.cancelPending();
  }
  std::string_view usbCommand;
  const uint32_t usbStarted=millis();unsigned usbCommands=0;
  for(unsigned bytes=0;bytes<128 && usbCommands<4 && diagnostics_.nativeAvailable() && uint32_t(millis()-usbStarted)<2;++bytes) {
    if(usbReceiver.feed(char(diagnostics_.nativeRead()),usbCommand)) {
      ++usbCommands;gsReplyPort=GS_REPLY_NATIVE_USB;processGs232Command(usbCommand);
    }
  }
#endif
  if (rotatorIspActive()) return;
  if((!RS485_SUPPORT && runtime_.controller.hardware.rs485()) || (!MODBUS_RTU_SUPPORT && runtime_.modbus.pc))return;
  if(MODBUS_RTU_SUPPORT && modbus_ && runtime_.modbus.pc){serviceModbusPc();return;}
  if ((runtime_.hud.config.uart && !runtime_.controller.hardware.hudRs485()) || runtime_.controller.hardware.pins.uartRx < 0 || runtime_.controller.hardware.pins.uartTx < 0)
    return;
  auto &receiver = pcSerialReceiver_;
  static uint32_t serialEpoch = 0;
  if (serialEpoch != runtime_.hud.selectionEpoch) {
    serialEpoch = runtime_.hud.selectionEpoch;
    receiver.cancelPending();
    while (Serial0.available())
      receiver.discard(char(Serial0.read()));
    receiver.cancelPending();
  }
  std::string_view command;
  const uint32_t started = millis();
  unsigned commands = 0;
  for (unsigned bytes = 0; bytes < 128 && commands < 4 && Serial0.available() && uint32_t(millis() - started) < 2; ++bytes) {
    const char byte=char(Serial0.read());
    if(RS485_SUPPORT && rs485Reply_)rs485Reply_->received(millis());
    if (receiver.feed(byte, command)) {
      ++commands;
      gsReplyPort = GS_REPLY_USB;
      if(command.empty() || command.front()!='@') {diagnostics_.dbgView("[PST RX] "); diagnostics_.dbgView(command, true);}
      processGs232Command(command);
    }
  }
  serviceUartTx();
}

void Network::handleBluetoothSerial() {
  uint32_t dropped = bluetooth_.droppedCommands();
  if (dropped != lastBtDropped_) {
    diagnostics_.dbgPrintln("[BT RX] dropped complete commands: queue capacity");
    lastBtDropped_ = dropped;
  }
  char bytes[512]; size_t size;
  const uint32_t started = millis();
  for (unsigned count = 0; count < 4 && uint32_t(millis() - started) < 2 && bluetooth_.receive(bytes, sizeof bytes, size); ++count) {
    gsReplyPort = GS_REPLY_BLUETOOTH;
    std::string_view command(bytes, size);
    diagnostics_.dbgView("[BT RX] "); diagnostics_.dbgView(command, true);
    processGs232Command(command);
  }
}

void Network::rotctldSend(const String &s) {
  bool sent = false;
  if (rotctldClient_ && rotctldClient_.connected()) {
    sent=tcpReply_.push({s.c_str(),s.length()},millis());
    if(sent)serviceTcpReply();
    else closeRotctld(); // bounded overload never truncates or reorders replies
  }
#if FORK_NATIVE_USB
  if (sent) {
    diagnostics_.dbgPrint("[TCP TX] ");
    String t = s;
    t.replace("\r", "");
    t.replace("\n", " | ");
    diagnostics_.dbgPrintln(t);
  }
#endif
}

void Network::serviceTcpReply() {
  const auto before=tcpReply_.size();
  if(!tcpReply_.service(millis(),[&](const char *data,size_t size) {
    const int n=::send(rotctldClient_.fd(),data,size,MSG_DONTWAIT);
    if(n>=0)return n;
    return errno==EAGAIN || errno==EWOULDBLOCK || errno==EINTR || errno==ENOMEM || errno==ENOBUFS ? -2 : -1;
  })) {closeRotctld();return;}
  if(tcpReply_.size()<before)hardware_.flashTx();
  if(tcpCloseAfterReply_ && tcpReply_.empty()) {tcpCloseAfterReply_=false;rotctldClient_.stop();}
}

void Network::processRotctldCommand(std::string_view input) {
#if ROTCTLD_SUPPORT

  if(processCommandApi(input,3))return;
  actions_.updatePosition();
  auto packet = runtime_.protocol.line(input, millis(), true);
  if (packet.matched) {
    if (packet.result == forkrot::Result::Ok || packet.result == forkrot::Result::Pending) {
      runtime_.targetValid = true;
      runtime_.lastTargetRxMs = millis();
    }
    runtime_.controller.tick(millis());
    hardware_.applyOutputs();
    if (packet.result == Result::Deferred && deferReply(packet, 3))
      return;
    if (!packet.reply.empty()) {
      rotctldSend(packet.reply.c_str());
    }
    return;
  }

  #endif
  if (input == "H4") { heapDiagnostics_.start(gsReplyPort == GS_REPLY_NATIVE_USB ? DiagnosticStream::Port::NativeUsb : gsReplyPort == GS_REPLY_USB ? DiagnosticStream::Port::Usb : DiagnosticStream::Port::Bluetooth,millis());return; }
  #if GS232_SUPPORT
  if (input.size() > 32) return;
  String cmd(input.data(), input.size());
  cmd.trim();
  if (!cmd.length()) {
    return;
  }

  hardware_.flashRx();

#if FORK_NATIVE_USB
  diagnostics_.dbgPrint("[TCP RX] ");
  diagnostics_.dbgPrintln(cmd);
#endif

  actions_.updatePosition();

  String lower = cmd;
  lower.toLowerCase();

  String upper = cmd;
  upper.toUpperCase();
  if (runtime_.hud.isHud() &&
      (upper == "P36" || upper == "P45" || upper == "O" || upper == "F" || upper == "O2" || upper == "F2")) {
    rotctldSend("RPRT -1\n");
    return;
  }
  if (upper == "P36") {
    actions_.setGsAzMode(36);
    return;
  }
  if (upper == "P45") {
    actions_.setGsAzMode(45);
    return;
  }

  // Standard GS-232 two-point calibration commands.
  if (upper == "O" || upper == "O2" || upper == "F" || upper == "F2") {
    actions_.captureGs232Cal(upper);
    return;
  }

  if (upper == "H") {
    rotctldSend("R L A C M T N S O F X1 X2 X3 X4\r\n");
    return;
  }
  if (upper == "H2") {
    rotctldSend("U D E C2 W T N S O2 F2 B\r\n");
    return;
  }
  if (upper == "H3") {
    String s = "P45 P36 MODE=";
    if (calibration_.state().gsAzMode == AZ_CUSTOM)
      s += String("CUSTOM ") + String(runtime_.controller.minimum,1) + ".." + String(runtime_.controller.maximum,1);
    else s += (calibration_.state().gsAzMode == 45 ? "450" : "360");
    s += " CAL=";
    s += calibration_.calibrationModeName();
    s += "\r\n";
    rotctldSend(s);
    return;
  }

  // Quit current network session.
  if (cmd == "q" || cmd == "Q" || lower == "\\quit" || lower == "quit") {
    rotctldSend("RPRT 0\n");
    tcpCloseAfterReply_=true;serviceTcpReply();
    return;
  }

  // Minimal info support.
  if (cmd == "_" || lower == "\\get_info" || lower == "get_info") {
    rotctldSend("G5500 " FORK_CHIP_NAME " v1.6.23 UA1CFM Look4Sat bridge\n");
    return;
  }

  // Some clients probe capabilities/help. Do not tear down the session.
  if (cmd == "?" || lower == "\\dump_caps" || lower == "dump_caps") {
    rotctldSend("RPRT 0\n");
    return;
  }

#if FORK_NATIVE_USB
  diagnostics_.dbgPrint("[TCP UNKNOWN] ");
  diagnostics_.dbgPrintln(cmd);
#endif
  rotctldSend("RPRT -1\n");

#else
(void)input;
#endif
}

void Network::handleRotctldTcp() {
#if ROTCTLD_SUPPORT
  if(!runtime_.controller.serviceBackground(millis(),rotctldServicedAt_))return;

  // Accept a client if none is currently connected.
  if (!rotctldClient_ || !rotctldClient_.connected()) {
    closeRotctld(); // clean old replies even when connected() already became false
    WiFiClient c = tcpServer_.accept();
    if (c) {
      rotctldClient_ = c;
      rotctldClient_.setNoDelay(true);
      const int fd=rotctldClient_.fd(),yes=1,idle=15,interval=5,count=3;
#if FORK_CLASSIC_ESP32 || FORK_C3 || FORK_S2
      limitTcpSocketMss(fd,536);
#endif
      ::setsockopt(fd,SOL_SOCKET,SO_KEEPALIVE,&yes,sizeof yes);
      ::setsockopt(fd,IPPROTO_TCP,TCP_KEEPIDLE,&idle,sizeof idle);
      ::setsockopt(fd,IPPROTO_TCP,TCP_KEEPINTVL,&interval,sizeof interval);
      ::setsockopt(fd,IPPROTO_TCP,TCP_KEEPCNT,&count,sizeof count);
      ++tcpSession_;
      tcpReceiver_.clear();tcpLinePending_=false;
#if FORK_NATIVE_USB
      diagnostics_.dbgPrintln("[TCP] Look4Sat/rotctld client connected");
#endif
    } else {
      return;
    }
  }

  // Reject extra accepted peers without leaving a listener backlog of buffers.
  serviceTcpReply();
  if(!rotctldClient_ || tcpCloseAfterReply_)return;
  if(tcpServer_.hasClient()) { auto extra=tcpServer_.accept();if(extra){abortTcpSocket(extra.fd());extra.stop();} }
  if(tcpLinePending_&&uint32_t(millis()-tcpLineAt_)>=1000){closeRotctld();return;}

  std::string_view command;
  const uint32_t started = millis();
  unsigned commands = 0;
  for (unsigned bytes = 0; bytes < 128 && commands < 4 && rotctldClient_ && uint32_t(millis() - started) < 2; ++bytes) {
    // Reserve the largest reply before consuming the next command. TCP flow
    // control then delays input instead of executing a command without room
    // to acknowledge it. A partial input line already owns this reservation.
    if(!tcpLinePending_ && tcpReply_.available()<COMMAND_REPLY_MAX+5)break;
    char byte;
    const int count = ::recv(rotctldClient_.fd(), &byte, 1, MSG_DONTWAIT);
    if (count != 1) {
      if (count == 0 || (errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR && errno != ENOMEM && errno != ENOBUFS)) closeRotctld();
      break;
    }
    if(byte!='\r'&&byte!='\n'&&!tcpLinePending_){tcpLinePending_=true;tcpLineAt_=millis();}
    if (tcpReceiver_.feed(byte, command)) { ++commands; processRotctldCommand(command); }
    if(byte=='\r'||byte=='\n')tcpLinePending_=false;
  }

#else

#endif
}
void Network::closeRotctld() {
  tcpReply_.clear();tcpCloseAfterReply_=false;
  const int fd=rotctldClient_.fd();
  if(fd>=0){abortTcpSocket(fd);++tcpAborts_;++tcpSession_;}
  rotctldClient_.stop();tcpReceiver_.clear();tcpLinePending_=false;
  #if COMMAND_API_SUPPORT
  commandInterruptedPorts_&=uint8_t(~(1u<<3));
  if(commandReplyPort_==3)commandReplySize_=commandReplySent_=0;
#endif
  for(auto &reply:deferred_)if(reply.port==3)reply.used=false;
}

bool Network::configureStation() {
#if WIFI_SUPPORT

  const auto &c=credentials_.network.wifi;
  const auto ip=[](uint32_t n){return IPAddress(uint8_t(n>>24),uint8_t(n>>16),uint8_t(n>>8),uint8_t(n));};
  const bool ok=c.automatic?radioWifi.config(ip(0),ip(0),ip(0)):radioWifi.config(ip(c.address),ip(c.gateway),ip(c.mask),ip(c.dns1),ip(c.dns2));
  if(!ok)diagnostics_.dbgPrintln("[WIFI] IP configuration failed; setup AP remains available");
  return ok;

#else
return false;
#endif
}
bool Network::startWifi() {
#if WIFI_SUPPORT

  if (ETHERNET_SUPPORTED && !ethernet_.begin(credentials_.network.ethernet))
    diagnostics_.dbgPrintln("[ETH] PHY start failed; Wi-Fi remains available");
  radioWifi.persistent(false);
  if (WIFI_COMPACT_BUFFERS || runtime_.recovery || FORK_C3 || FORK_S2 || (FORK_CLASSIC_ESP32 && runtime_.controller.hardware.backend() == BT_ESP32_SPP)) {
    compactWifi_ = initCompactWifi() == ESP_OK;
    if (!compactWifi_) return false; // never fall back to a larger buffer profile on OOM
  } else if (FORK_CLASSIC_ESP32) {
    bufferedWifi_ = initControllerWifi() == ESP_OK;
    if (!bufferedWifi_) return false;
  } else if (SELECTED_BOARD == BOARD_CROWPANEL_21) {
    bufferedWifi_ = initBufferedWifi() == ESP_OK;
    if (!bufferedWifi_) return false;
  }
  radioWifi.setSleep(false);
  // The policy below owns retries; Arduino's event callback must not launch
  // an independent reconnect after we deliberately return to AP-only mode.
  radioWifi.setAutoReconnect(false);
  if (apAlwaysOn())
    restoreApOnlyAfterReconnectFail();
  if (!runtime_.recovery && credentials_.wifiSsid.length() && runtime_.hud.config.wifi != HudWifi::Host) {
    diagnostics_.dbgPrintln(apAlwaysOn() ? "[WIFI] starting STA; AP remains available"
                                         : "[WIFI] starting STA; AP reserved for fallback");
    if (radioWifi.mode(apAlwaysOn() ? WIFI_AP_STA : WIFI_STA)) {
      if(configureStation())radioWifi.begin(credentials_.wifiSsid.c_str(), credentials_.wifiPass.c_str());
      const uint32_t started = millis();
      while (radioWifi.status() != WL_CONNECTED && uint32_t(millis() - started) < WifiFallback::AttemptMs)
        delay(100);
    }
  }
  const bool connected = radioWifi.status() == WL_CONNECTED;
  if (connected) {
    diagnostics_.dbgPrint(apAlwaysOn() ? "[WIFI] STA connected, AP remains, IP = "
                                       : "[WIFI] STA connected, AP off, IP = ");
    diagnostics_.dbgPrintln(radioWifi.localIP().toString());
  } else if (!apAlwaysOn() || radioWifi.getMode() != WIFI_AP) {
    restoreApOnlyAfterReconnectFail();
  }
  serviceApSubnet();
  wifiFallback_.reset(millis(), connected);
  setupCommandUdp();
  if (!runtime_.recovery) {
  #if HUD_UDP_SUPPORT
  if (!hudPortValid(runtime_.hud.config.port, runtime_.loggerSettings.n1mmPort,
                    runtime_.loggerSettings.pstPort, runtime_.loggerSettings.reportPort) ||
      !hudUdp_.begin(runtime_.hud.config.port,4*HUD_FRAME_MAX))
    diagnostics_.dbgPrintln("[HUD] UDP port unavailable");
  else if (!hudUdp_.setIpPrecedence(4))
    diagnostics_.dbgPrintln("[HUD] UDP priority unavailable; using default queue");
  #endif
  #if ROTCTLD_SUPPORT
  tcpServer_.begin();
  #endif
  }
  actions_.setupWeb();
  heapAfterWifi_ = heapFreeBytes();
  diagnostics_.dbgPrintln(apAlwaysOn() ? "[WIFI] AP always on; startup retry 2s x3, then 30s; attempt 8s"
                                       : "[WIFI] STA preferred; AP fallback; startup retry 2s x3, then 30s; attempt 8s");
  return runtime_.recovery ? (radioWifi.getMode() == WIFI_AP) : true;

#else
if(ETHERNET_SUPPORTED && !ethernet_.begin(credentials_.network.ethernet))return false;
  setupCommandUdp();
#if HUD_UDP_SUPPORT
  if(!runtime_.recovery)hudUdp_.begin(runtime_.hud.config.port,4*HUD_FRAME_MAX);
#endif
#if ROTCTLD_SUPPORT
  if(!runtime_.recovery)tcpServer_.begin();
#endif
  actions_.setupWeb();heapAfterWifi_=heapFreeBytes();return true;
#endif
}

bool Network::restoreApOnlyAfterReconnectFail() {
#if WIFI_SUPPORT

  const IPAddress apIP = wifiSetupAp_ && (radioWifi.getMode() & WIFI_AP)
                             ? radioWifi.softAPIP() : IPAddress(192, 168, 4, 1);
  // No driver deinit/reinit: keep the compact buffer configuration. The mode
  // transition stops the failed STA and releases its connection state.
  if (radioWifi.getMode() & WIFI_STA) radioWifi.disconnect(false, false);
  if (!radioWifi.mode(WIFI_AP)) {
    diagnostics_.dbgPrintln("[WIFI] AP mode failed");
    return false;
  }
  const IPAddress apMask(255, 255, 255, 0);
  char apName[33];
  std::snprintf(apName, sizeof apName, "G5500-%s-%06llX", runtime_.recovery ? "Recovery" : runtime_.hud.isHud() ? "HUD" : "Rotator",
                static_cast<unsigned long long>(runtime_.hud.id & 0xffffff));
  const bool configured = radioWifi.softAPConfig(apIP, apIP, apMask);
  const bool started = !runtime_.recovery && credentials_.apPass.length() >= 8 ? radioWifi.softAP(apName, credentials_.apPass.c_str())
                                                         : radioWifi.softAP(apName);
  heapAfterAp_ = heapFreeBytes(); // zero means AP has not been started this boot
  diagnostics_.dbgPrintln(configured && started ? String("[WIFI] AP ready at ") + apIP.toString()
                                               : String("[WIFI] AP start failed"));
  return configured && started;

#else
  return false;
#endif
}

PanelApResult Network::panelApAllowed(bool enable) const {
  if(!WIFI_SUPPORT)return PanelApResult::Unavailable;
  if(runtime_.networkTrial || runtime_.recovery)return PanelApResult::Required;
  const bool required=credentials_.network.choice==NetworkChoice::Ap || credentials_.network.choice==NetworkChoice::SharedHost ||
      wifiSetupAp_ || runtime_.networkTrial || runtime_.recovery || runtime_.hud.config.wifi==HudWifi::Host ||
      (runtime_.hud.config.wifi==HudWifi::Existing && runtime_.controller.hardware.forceAp);
  const PanelApPolicy policy{bool(WIFI_SUPPORT),runtime_.controller.controlActive(),
      required,credentials_.wifiSsid.length()!=0,ethernetConnected(),
      heapFreeBytes()>=MemoryGuard::CriticalFree && heapMaxBlockBytes()>=MemoryGuard::CriticalBlock};
  return policy.check(enable);
}
bool Network::requestPanelAp(bool enable) {
  const auto allowed=panelApAllowed(enable);
  if(allowed!=PanelApResult::Idle){panelApResult_.store(allowed);return false;}
  int expected=-1;
  if(!panelApRequest_.compare_exchange_strong(expected,-2))return false;
  panelApResult_.store(PanelApResult::Pending);panelApRequest_.store(enable?1:0);return true;
}
bool Network::servicePanelAp() {
#if WIFI_SUPPORT
  const int request=panelApRequest_.load();
  if(request<0)return false;
  const auto allowed=panelApAllowed(request!=0);
  if(allowed==PanelApResult::Busy)return true; // A motor command may have arrived after the tap.
  panelApRequest_.store(-1);
  if(allowed!=PanelApResult::Idle){panelApResult_.store(allowed);return true;}
  wifiConnectPending_=false;
  panelWiredOnly_=false;
  bool ok=false;
  if(request) {
    ok=restoreApOnlyAfterReconnectFail();
    panelApOnly_.store(ok);
    wifiFallback_.reset(millis(),false);
  } else {
    panelApOnly_.store(false);
    if(credentials_.wifiSsid.length()) {
      ok=radioWifi.mode(WIFI_STA) && configureStation();
      if(ok){radioWifi.begin(credentials_.wifiSsid.c_str(),credentials_.wifiPass.c_str());wifiFallback_.beginAttempt(millis());}
    } else {ok=radioWifi.mode(WIFI_OFF);panelWiredOnly_=ok;}
    if(!ok){panelApOnly_.store(restoreApOnlyAfterReconnectFail());}
  }
  panelApResult_.store(ok?PanelApResult::Applied:PanelApResult::Failed);
  diagnostics_.dbgPrintln(ok?(request?"[WIFI] panel: AP only; STA stopped":"[WIFI] panel: AP off; uplink restored"):
      "[WIFI] panel mode change failed");
  return true;
#else
  return false;
#endif
}

void Network::serviceApSubnet() {
#if WIFI_SUPPORT

  // The setup browser still uses the original AP address. Defer an overlap
  // adjustment until reboot so DHCP success cannot move that page out of reach.
  if (runtime_.recovery || wifiSetupAp_ || (!ethernetConnected() && radioWifi.status() != WL_CONNECTED) || !(radioWifi.getMode() & WIFI_AP))
    return;
  const bool wifi=radioWifi.status()==WL_CONNECTED;
  const uint32_t sta=wifi?uint32_t(radioWifi.localIP()):0, mask=wifi?uint32_t(radioWifi.subnetMask()):0;
  uint32_t eth=0,ethMask=0;
#if ETHERNET_SUPPORT
  if(ethernetConnected()) { eth=uint32_t(ETH.localIP());ethMask=uint32_t(ETH.subnetMask()); }
#endif
  const uint32_t ap=uint32_t(radioWifi.softAPIP());
  if(!apSubnetOverlaps(ap,sta,mask) && !apSubnetOverlaps(ap,eth,ethMask)) return;
  const uint32_t chosen=serviceApAddress(sta,mask,eth,ethMask);
  if (chosen && radioWifi.softAPConfig(IPAddress(chosen), IPAddress(chosen), IPAddress(255, 255, 255, 0))) {
    diagnostics_.dbgPrint("[WIFI] AP subnet changed to avoid uplink overlap: ");
    diagnostics_.dbgPrintln(radioWifi.softAPIP().toString());
  }

#else

#endif
}

void Network::formatAddresses(char *text, size_t capacity, const char *separator, bool own, bool accessPoint) const {
  char sta[16]{}, ap[16]{}, eth[16]{};
  const auto address = [](char *out, const IPAddress &ip) {
    std::snprintf(out, 16, "%u.%u.%u.%u", unsigned(ip[0]), unsigned(ip[1]),
                  unsigned(ip[2]), unsigned(ip[3]));
  };
  if (radioWifi.status() == WL_CONNECTED) address(sta, radioWifi.localIP());
  if (radioWifi.getMode() & WIFI_AP) address(ap, radioWifi.softAPIP());
  if (ethernetConnected()) address(eth, ethernetIP());
  formatNetworkAddresses(text, capacity, sta, ap, separator, eth, own, accessPoint);
}

void Network::connectWifi(const String &ssid, const String &password) {
#if WIFI_SUPPORT

  credentials_.wifiSsid = ssid;
  credentials_.wifiPass = password;
  panelApOnly_.store(false);panelApRequest_.store(-1);panelApResult_.store(PanelApResult::Idle);
  panelWiredOnly_=false;
  // Keep the setup browser reachable until the next reboot, including on ESP32.
  wifiSetupAp_ = true;
  wifiConnectPending_ = true;
  wifiConnectRequestedMs_ = millis();

#else
(void)ssid;(void)password;
#endif
}

void Network::serviceWifiReconnect() {
#if WIFI_SUPPORT
  // Driver mode/channel/subnet changes can block for hundreds of milliseconds.
  // Keep the current link and pending work intact until local motion settles;
  // a HUD has no local motor loop and can maintain its radio immediately.
  if(!wifiMaintenanceAllowed())return;
  if(servicePanelAp())return;
  if(panelApOnly_.load())return;
  const bool wired=ethernetConnected();
  if(panelWiredOnly_) {
    if(wired)return;
    panelWiredOnly_=false;
    if(!restoreApOnlyAfterReconnectFail())panelApResult_.store(PanelApResult::Failed);
    wifiFallback_.reset(millis(),false);return;
  }
  if(wired!=ethernetWasConnected_) {
    ethernetWasConnected_=wired;
    diagnostics_.dbgPrintln(wired ? String("[ETH] IP = ")+ethernetIP().toString()
                                : String("[ETH] disconnected or waiting for DHCP"));
  }
  if (wifiConnectPending_) {
    // Finish sending the save response before changing the radio channel.
    if (uint32_t(millis() - wifiConnectRequestedMs_) < 250) return;
    wifiConnectPending_ = false;
    if (!(radioWifi.getMode() & WIFI_AP)) restoreApOnlyAfterReconnectFail();
    radioWifi.disconnect(false, false);
    if (radioWifi.mode(WIFI_AP_STA))
      if(configureStation())radioWifi.begin(credentials_.wifiSsid.c_str(), credentials_.wifiPass.c_str());
    wifiFallback_.beginAttempt(millis());
    return;
  }
  serviceApSubnet();
  if (runtime_.hud.config.wifi == HudWifi::Host)
    return;
  const auto action =
      wifiFallback_.update(millis(), credentials_.wifiSsid.length() != 0, radioWifi.status() == WL_CONNECTED,
                           (radioWifi.getMode() & WIFI_AP) != 0, apAlwaysOn());
  if (action == WifiAction::StopAp) {
    if (radioWifi.mode(WIFI_STA)) diagnostics_.dbgPrintln("[WIFI] STA connected; fallback AP stopped");
    else diagnostics_.dbgPrintln("[WIFI] failed to stop fallback AP");
  } else if (action == WifiAction::StartAp) {
    restoreApOnlyAfterReconnectFail();
  } else if (action == WifiAction::ReconnectSta) {
    diagnostics_.dbgPrintln("[WIFI] STA lost; immediate reconnect before fallback");
    if (!radioWifi.reconnect()) diagnostics_.dbgPrintln("[WIFI] immediate STA reconnect failed");
  } else if (action == WifiAction::StartSta) {
    diagnostics_.dbgPrintln("[WIFI] STA reconnect attempt; AP remains during attempt");
    if (radioWifi.mode(WIFI_AP_STA))
      if(configureStation())radioWifi.begin(credentials_.wifiSsid.c_str(), credentials_.wifiPass.c_str());
  }

#else

#endif
}

void Network::setupLoggerUdp() {
#if (N1MM_SUPPORT || PSTROTATOR_SUPPORT) && (WIFI_SUPPORT || ETHERNET_SUPPORT)

  n1mmUdp.stop();
  pstUdp.stop();
  bool a = !N1MM_SUPPORT || n1mmUdp.begin(runtime_.loggerSettings.n1mmPort),
       b = !PSTROTATOR_SUPPORT || pstUdp.begin(runtime_.loggerSettings.pstPort);
  if (!a || !b) {
    runtime_.controller.fault = "udp_bind_failed";
  }
  for (auto &peer : reportPeers) {
    peer.used = false;
  }

#else

#endif
}

void Network::serviceLoggerUdp() {
#if (N1MM_SUPPORT || PSTROTATOR_SUPPORT) && (WIFI_SUPPORT || ETHERNET_SUPPORT)

  const uint32_t started = millis();
  for (DatagramSocket *socket : {&n1mmUdp, &pstUdp}) {
    if((socket==&n1mmUdp && !N1MM_SUPPORT) || (socket==&pstUdp && !PSTROTATOR_SUPPORT))continue;
    for (unsigned count = 0; count < 2 && uint32_t(millis() - started) < 2; ++count) {
      uint32_t address=0;uint16_t port=0;
      const int size=socket->receiveInto(loggerRx_,sizeof loggerRx_,address,port);
      if(size==-1)break;
      if(size<=0){++udpDropped_;continue;}
      const IPAddress sender(address);
      const std::string_view text(reinterpret_cast<const char *>(loggerRx_),size_t(size));
      auto packet = runtime_.protocol.datagram(text, millis());
      if (packet.result == forkrot::Result::Invalid) {
        diagnostics_.dbgPrintln("[UDP] rejected invalid packet");
        continue;
      }
      if (packet.matched) {
        hardware_.flashRx();
        runtime_.lastTargetRxMs = millis();
        if (packet.result == forkrot::Result::Ok || packet.result == forkrot::Result::Pending) {
          runtime_.targetValid = true;
        }
      }
      if (packet.matched && text.find("N1MMRotor") != std::string_view::npos) {
        bool known = false;
        for (auto peer : reportPeers) {
          if (peer.used && peer.address == sender) {
            known = true;
          }
        }
        if (!known) {
          reportPeers[nextReportPeer] = {sender, true};
          nextReportPeer = (nextReportPeer + 1) % 8;
        }
      }
      if (!packet.reply.empty()) {
        if (socket->send(uint32_t(sender), runtime_.loggerSettings.pstPort + 1, packet.reply))
          hardware_.flashTx();
      }
    }
  }
  if (N1MM_SUPPORT && runtime_.controller.available() && uint32_t(millis() - lastReportMs) >= 500) {
    lastReportMs = millis();
    const auto message = runtime_.protocol.positionReport(runtime_.currentAz);
    for (auto peer : reportPeers) {
      if (peer.used) {
        n1mmUdp.send(uint32_t(peer.address), runtime_.loggerSettings.reportPort, message);
      }
    }
    IPAddress host;
    if (!runtime_.loggerSettings.reportHost.empty() &&
        host.fromString(runtime_.loggerSettings.reportHost.c_str()) && host.type() == IPv4) {
      n1mmUdp.send(uint32_t(host), runtime_.loggerSettings.reportPort, message);
    }
  }

#else

#endif
}
void Network::serviceModbusPc() {
#if MODBUS_RTU_SUPPORT

  if(!modbus_||!runtime_.modbus.pc)return;
  auto &m=*modbus_;mb::Frame frame;
  for(unsigned i=0;i<2&&m.pc.read(frame);++i) {
    if(!frame.data[0]||frame.data[0]>247||uint32_t(micros()-frame.at)>80000){++m.pcRejected;continue;}
    ++m.pcReceived;
    if(m.pcResponse.size){++m.pcRejected;continue;} // One outstanding PC request.
    if(m.busReady&&runtime_.hud.isHud())m.link.pcRequest(frame,micros());
    else if(frame.data[0]==runtime_.modbus.address) {
      if(!runtime_.recovery)actions_.updatePosition();
      m.pcResponse=m.link.registers().process(frame,millis());m.pcResponse.at=micros();hardware_.applyOutputs();
    }
  }
  if(!m.pcResponse.size&&m.link.pcReply(m.pcResponse))m.pcResponse.at=micros();
  if(m.pcResponse.size&&uint32_t(micros()-m.pcResponse.at)>80000){m.pcResponse.size=0;++m.pcTimeouts;}
  if(m.pcResponse.size&&m.pc.send(m.pcResponse))m.pcResponse.size=0;
  runtime_.modbusStatus.received=m.link.received+m.pcReceived;
  runtime_.modbusStatus.rejected=m.link.rejectedFrames()+m.pcRejected+m.bus.rejected()+m.pc.rejected();
  runtime_.modbusStatus.timeouts=m.link.timeouts+m.pcTimeouts;

#else

#endif
}
void Network::serviceModbusBus() {
#if MODBUS_RTU_SUPPORT

  if(!modbus_||!modbus_->busReady)return;
  auto &m=*modbus_;mb::Frame frame;
  for(unsigned i=0;i<4&&m.bus.read(frame);++i) {
    if(!runtime_.recovery)actions_.updatePosition();
    m.link.receive(frame,micros(),millis(),[&](const mb::Frame &f){return m.bus.send(f);},
      [&](uint8_t address,const uint8_t *p,size_t n,uint32_t at){runtime_.hud.receive({address,runtime_.hud.config.port,true},p,n,at);});
    hardware_.applyOutputs();
  }
  m.link.service(micros(),millis(),m.bus.idle(),[&](const mb::Frame &f){return m.bus.send(f);});
  runtime_.modbusStatus={m.link.received+m.pcReceived,m.link.rejectedFrames()+m.pcRejected+m.bus.rejected()+m.pc.rejected(),m.link.timeouts+m.pcTimeouts,m.link.passes(),m.link.recoveries(),m.link.owner(),m.link.fault()};

#else

#endif
}
namespace {
uint32_t uartFormat(const UartConfig &port) {
  if(port.parity==1)return port.stopBits==2?SERIAL_8E2:SERIAL_8E1;
  if(port.parity==2)return port.stopBits==2?SERIAL_8O2:SERIAL_8O1;
  return port.stopBits==2?SERIAL_8N2:SERIAL_8N1;
}
}
pd3050::Reply Network::rotatorIspRequest(std::string_view command) {
  if (command != "open") return rotatorIsp_.request(command, millis());
  const auto &hardware = runtime_.controller.hardware;
  const auto &pins = hardware.pins;
  if (runtime_.recovery || runtime_.setup.required || runtime_.controller.controlActive() ||
      runtime_.controller.sequenceCount())
    return pd3050::error(409, "Завершите движение и настройку пульта.");
  if (pins.uartRx < 0 || pins.uartTx < 0 || hardware.rs485() || runtime_.modbus.pc || hudUart_)
    return pd3050::error(409, "Для прошивки нужен свободный TTL-порт PC/GS-232.");
  const auto &settings = runtime_.modbus.uart0;
  const auto parity = settings.parity == 1 ? UART_PARITY_EVEN :
                      settings.parity == 2 ? UART_PARITY_ODD : UART_PARITY_DISABLE;
  const auto stop = settings.stopBits == 2 ? UART_STOP_BITS_2 : UART_STOP_BITS_1;
  const auto reply = rotatorIsp_.open(UART_NUM_0, settings.baud, parity, stop, millis());
  if (reply.status == 200) {
    uartReply_.clear();
    pcSerialReceiver_ = {};
  }
  return reply;
}
bool Network::beginSerial() {
  uartReply_.clear();
  const auto &config = runtime_.controller.hardware;
  if(!runtime_.recovery && MODBUS_RTU_SUPPORT && (runtime_.modbus.pc||runtime_.modbus.bus) && !modbus_)return false;
  if(!runtime_.recovery && MODBUS_RTU_SUPPORT && runtime_.modbus.wiring(config,runtime_.hud.config.uart && HUD_UART_SUPPORT))return false;
  if(MODBUS_RTU_SUPPORT && modbus_ && runtime_.modbus.pc) {
    if(!modbus_->pc.begin(0,config.pins.uartRx,config.pins.uartTx,config.pins.uartDe,runtime_.modbus.uart0))return false;
  } else if ((RS485_SUPPORT || !config.rs485()) && (MODBUS_RTU_SUPPORT || !runtime_.modbus.pc) && config.pins.uartRx >= 0 && config.pins.uartTx >= 0) {
    if (RS485_SUPPORT && config.rs485()) {
      if(heapFreeBytes()<sizeof(Rs485Reply)+MemoryGuard::CriticalFree ||
          heapMaxBlockBytes()<sizeof(Rs485Reply)+MemoryGuard::CriticalBlock) return false;
      rs485Reply_.reset(new(std::nothrow) Rs485Reply);
      if(!rs485Reply_)return false;
      rs485Reply_->configure(runtime_.modbus.uart0);
      // Receive until the driver owns a complete transmission. RTS is released
      // by IDF after the last stop bit, rather than when write() returns.
      digitalWrite(config.pins.uartDe, LOW);
      pinMode(config.pins.uartDe, OUTPUT);
      Serial0.setTxBufferSize(2048);
    } else if (WEB_INTERFACE_ENABLED) {
      // ISP calibration sends a pulse while its frame is still in flight.
      Serial0.setTxBufferSize(512);
    }
    if (runtime_.hud.config.uart && !config.hudRs485()) {
      if (config.pins.hudReady>=0) pinMode(config.pins.hudReady,INPUT);
    }
    Serial0.begin(runtime_.modbus.uart0.baud, uartFormat(runtime_.modbus.uart0), config.pins.uartRx, config.pins.uartTx);
    if (RS485_SUPPORT && config.rs485() && (!Serial0.setPins(-1, -1, -1, config.pins.uartDe) ||
        !Serial0.setMode(UART_MODE_RS485_HALF_DUPLEX))) return false;
  }
  if(MODBUS_RTU_SUPPORT && modbus_ && runtime_.modbus.bus) {
    if(!modbus_->bus.begin(1,config.pins.hudRx,config.pins.hudTx,config.pins.hudDe,runtime_.modbus.uart1) ||
        !modbus_->link.begin(runtime_.modbus,runtime_.hud.isHud(),uint32_t(runtime_.hud.boot),micros()))return false;
    modbus_->busReady=true;
  } else if (HUD_UART_SUPPORT && RS485_SUPPORT && runtime_.hud.config.uart && config.hudRs485()) {
    if (!hud485_) return false;
    auto &serial=hud485_->serial;
    digitalWrite(config.pins.hudDe, LOW);pinMode(config.pins.hudDe, OUTPUT);
    serial.setRxBufferSize(2048);serial.setTxBufferSize(2048);
    serial.begin(runtime_.modbus.uart1.baud, uartFormat(runtime_.modbus.uart1), config.pins.hudRx, config.pins.hudTx);
    if (!serial.setPins(-1,-1,-1,config.pins.hudDe) || !serial.setMode(UART_MODE_RS485_HALF_DUPLEX)) return false;
  }
  heapBeforeBt_ = heapFreeBytes();
  const auto backend = (runtime_.recovery || !BLUETOOTH_SUPPORT) ? BT_NONE : runtime_.controller.hardware.backend();
  if (backend == BT_ESP32_SPP && (heapFreeBytes() < 98304 || heapMaxBlockBytes() < 32768)) return false;
  btReady_ = bluetooth_.begin(backend,runtime_.controller.hardware.pins);
  if (!btReady_) diagnostics_.dbgPrintln("[BT] initialization failed; USB and network remain available");
  heapAfterBt_ = heapFreeBytes();
  return btReady_;
}

} // namespace forkrot

namespace forkrot {
bool Network::hudPortValid(unsigned port, unsigned n1mm, unsigned pst, unsigned report) const {
  return portsValid(port,n1mm,pst,report,runtime_.loggerSettings.commandPort);
}
void Network::beginHud() {
#if HUD_SUPPORT

  const auto &line=runtime_.controller.hardware.hudRs485()?runtime_.modbus.uart1:runtime_.modbus.uart0;
  runtime_.hud.config.link.baud=line.baud;
  runtime_.hud.config.link.frameBits=line.frameBits();
  runtime_.hud.begin(ESP.getEfuseMac() & 0xffffffffffffULL, (uint64_t(esp_random()) << 32) | esp_random());
  runtime_.hud.setTransport(this);
  if (HUD_UART_SUPPORT && RS485_SUPPORT && runtime_.hud.config.uart && runtime_.controller.hardware.hudRs485() && !runtime_.modbus.bus) {
    if (heapFreeBytes() >= sizeof(Rs485Link)+MemoryGuard::CriticalFree &&
        heapMaxBlockBytes() >= sizeof(Rs485Link)+MemoryGuard::CriticalBlock)
      hud485_.reset(new (std::nothrow) Rs485Link);
    if (hud485_) hud485_->link.begin(runtime_.hud.isHud(),runtime_.hud.boot,millis(),runtime_.modbus.uart1);
    else runtime_.hud.catalogError=true;
  } else if (HUD_UART_SUPPORT && runtime_.hud.config.uart && !runtime_.controller.hardware.hudRs485() && !runtime_.modbus.bus) {
    hudUart_.reset(new (std::nothrow) UartLink);
    if (hudUart_) hudUart_->tx.setPaced(runtime_.hud.config.link.paced());
    if (!hudUart_)
      runtime_.hud.catalogError = true;
  }
  if (runtime_.hud.config.uart && !runtime_.controller.hardware.hudRs485() && (runtime_.controller.hardware.pins.uartRx < 0 || runtime_.controller.hardware.pins.uartTx < 0)) {
    runtime_.hud.config.uart = false;
    runtime_.hud.catalogError = true;
  }

#else
runtime_.hud.begin(ESP.getEfuseMac() & 0xffffffffffffULL,(uint64_t(esp_random())<<32)|esp_random());
#endif
#if MODBUS_RTU_SUPPORT
  if(MODBUS_RTU_SUPPORT && !runtime_.recovery && (runtime_.modbus.pc||runtime_.modbus.bus)) {
    modbus_.reset(new(std::nothrow) ModbusLink(runtime_));
    if(MODBUS_RTU_SUPPORT && modbus_)modbus_->link.registers().begin(uint32_t(runtime_.hud.boot));
    else runtime_.hud.catalogError=true;
  }
#endif
}
bool Network::sendHud(const HudEndpoint &e, const uint8_t *bytes, size_t size) {
  bool sent=false; int error=0;
#if HUD_SUPPORT
  if(e.mqtt) {
    sent=mqtt_ && mqtt_->sendHud(e,bytes,size);
  } else if(e.uart) {
#if HUD_UART_SUPPORT
    if(runtime_.hud.config.uart) {
#if MODBUS_RTU_SUPPORT
      if(modbus_ && runtime_.modbus.bus)sent=modbus_->link.enqueue(uint8_t(e.address),bytes,size,millis());
      else
#endif
#if RS485_SUPPORT
      if(hud485_)sent=hud485_->link.enqueue(bytes,size,millis());
      else
#endif
      if(hudUart_)sent=hudUart_->tx.enqueue(bytes,size);
    }
#endif
  } else {
#if HUD_UDP_SUPPORT
    const uint32_t ioStarted=micros();
    sent=hudUdp_.send(e.address,e.port,{reinterpret_cast<const char *>(bytes),size},&error);
    if(runtime_.controller.controlActive())runtimeMetrics.hudSendMaxUs=std::max(runtimeMetrics.hudSendMaxUs,uint32_t(micros()-ioStarted));
#endif
  }
#else
  (void)e;(void)bytes;(void)size;
#endif
  if(sent)++runtime_.hud.sent;
  else {++runtime_.hud.sendErrors;runtime_.hud.sendErrno=error;}
  return sent;
}

bool Network::deferReply(const Packet &p, uint8_t port) {
#if HUD_SUPPORT

  if (p.result != Result::Deferred)
    return false;
  // GS-232 motion commands have no success reply. On a half-duplex PC link,
  // a delayed error could collide with the PC's next request; it stays in HUD
  // status instead. Queries still receive their immediate position response.
  if (port == 0 && runtime_.controller.hardware.rs485()) return true;
  for (auto &reply : deferred_)
    if (!reply.used) {
      reply = {runtime_.hud.requestId(),
               port == 3   ? tcpSession_
               : port == 1 ? bluetooth_.sessionId()
                           : 0,
               port, p.reply.rfind("RPRT ", 0) == 0, true};
      return true;
    }
  if (port == 3)
    rotctldSend("RPRT -1\n");
  else
    sendReply("?>\r\n");
  return true;

#else
(void)p;(void)port;return false;
#endif
}
void Network::resetHudInputs() {
#if HUD_SUPPORT

  if (inputEpoch_ == runtime_.hud.selectionEpoch)
    return;
  inputEpoch_ = runtime_.hud.selectionEpoch;
  if(MODBUS_RTU_SUPPORT && modbus_ && modbus_->busReady)modbus_->link.cancel();
  bluetooth_.discardInput();
  int queued = 0;
  if (rotctldClient_ && ::ioctl(rotctldClient_.fd(), FIONREAD, &queued) < 0)
    closeRotctld(); // A failed socket cannot provide a safe input boundary.
  tcpReceiver_.select(queued > 0 ? size_t(queued) : 0);
  // Keep the TCP session identity: replies to accepted commands still belong
  // to this logger, including commands acknowledged after the selection changed.
  setupLoggerUdp(); // Closing the sockets discards every buffered old-selection datagram.
  for (auto &peer : reportPeers)
    peer.used = false;

#else

#endif
}
void Network::serviceHud(bool advanceSimulation) {
#if HUD_SUPPORT

  resetHudInputs();
  auto &hud = runtime_.hud;
  const uint32_t started = millis();
#if HUD_UDP_SUPPORT
  for (unsigned i = 0; i < 4 && uint32_t(millis() - started) < 2; ++i) {
    uint32_t address = 0;
    uint16_t port = 0;
    const uint32_t ioStarted=micros();
    const int n = hudUdp_.receiveInto(hudRx_.data(), hudRx_.size(), address, port);
    if(runtime_.controller.controlActive())runtimeMetrics.hudReceiveMaxUs=std::max(runtimeMetrics.hudReceiveMaxUs,uint32_t(micros()-ioStarted));
    if (n == -1)
      break;
    if (n > 0)
      hud.receive({address, port, false}, hudRx_.data(), size_t(n), millis());
  }
#endif
  if (HUD_UART_SUPPORT && hud.config.uart && hudUart_) {
    for (unsigned i = 0; i < 256 && Serial0.available() && uint32_t(millis() - started) < 2; ++i) {
      const auto n = hudUart_->decoder.feed(uint8_t(Serial0.read()), hudRx_.data(), hudRx_.size());
      if (n)
        hud.receive({0, hud.config.port, true}, hudRx_.data(), n, millis());
    }
    const int available = Serial0.availableForWrite();
    const auto &pins=runtime_.controller.hardware.pins;
    hudUart_->gate.service(millis(),hud.config.link,pins.hudReady>=0,
        pins.hudReady<0 || bool(digitalRead(pins.hudReady))==hud.config.link.readyHigh,
        available>0?size_t(available):0,hudUart_->tx,
        [](const uint8_t *data,size_t n) { return Serial0.write(data,n); });
  }
  if (HUD_UART_SUPPORT && RS485_SUPPORT && hud.config.uart && hud485_) {
    auto &serial=hud485_->serial;
    for (unsigned i=0;i<512 && serial.available() && uint32_t(millis()-started)<3;++i)
      hud485_->link.feed(uint8_t(serial.read()),millis(),[&](const uint8_t *p,size_t n) {
        hud.receive({0,hud.config.port,true},p,n,millis());
      });
    const int available=serial.availableForWrite();
    hud485_->link.service(millis(),available>0?size_t(available):0,
        [&](const uint8_t *p,size_t n) { return serial.write(p,n); },
        [] { return uart_wait_tx_done(UART_NUM_1,0)==ESP_OK; });
  }
  serviceModbusBus();
  const uint32_t hudStarted=micros();
  hud.service(millis(), advanceSimulation);
  if(runtime_.controller.controlActive())runtimeMetrics.hudServiceMaxUs=std::max(runtimeMetrics.hudServiceMaxUs,uint32_t(micros()-hudStarted));
  for (auto &reply : deferred_)
    if (reply.used) {
      const auto r = hud.result(reply.id);
      if (r.result == Result::Deferred)
        continue;
      reply.used = false;
      if (reply.port == 3 && reply.session != tcpSession_)
        continue;
      if (reply.port == 1 && reply.session != bluetooth_.sessionId())
        continue;
      const bool success = r.result == Result::Ok || r.result == Result::Pending;
      const char *text = reply.ham ? (success                       ? "RPRT 0\n"
                                      : r.result == Result::Ignored ? "RPRT -8\n"
                                                                    : "RPRT -1\n")
                                   : (success || r.result == Result::Ignored ? "" : "?>\r\n");
      if (!*text)
        continue;
      if (reply.port == 3)
        rotctldSend(text);
      else {
        const auto saved = gsReplyPort;
        gsReplyPort = GsReplyPort(reply.port);
        sendReply(text);
        gsReplyPort = saved;
      }
    }

#else
(void)advanceSimulation;
serviceModbusBus();
#endif
}
} // namespace forkrot
