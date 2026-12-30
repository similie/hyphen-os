// Checks the Bluetooth link of a device from a Mac (docs/bluetooth.md). It only reads: no settings, no functions.
// Build and start it with ./check.sh. macOS asks for the pairing code itself.
import CoreBluetooth
import Foundation

let service = CBUUID(string: "0b66ce74-8b25-4738-bd70-74ba043a632b")
let toDevice = CBUUID(string: "0b66ce75-8b25-4738-bd70-74ba043a632b")
let toPhone = CBUUID(string: "0b66ce76-8b25-4738-bd70-74ba043a632b")

func option(_ name: String, _ standard: String) -> String {
  guard let at = CommandLine.arguments.firstIndex(of: "--" + name), at + 1 < CommandLine.arguments.count
  else { return standard }
  return CommandLine.arguments[at + 1]
}
let out = FileHandle(forWritingAtPath: option("out", "/dev/stdout"))!
let watch = Double(option("watch", "75"))!
let wait = Double(option("wait", "120"))!
let started = Date()
func say(_ text: String) {
  out.write(String(format: "%6.1f  %@\n", Date().timeIntervalSince(started), text).data(using: .utf8)!)
}
func end(_ text: String, _ code: Int32) -> Never { say(text); exit(code) }

final class Check: NSObject, CBCentralManagerDelegate, CBPeripheralDelegate {
  var central: CBCentralManager!
  var device: CBPeripheral?
  var write: CBCharacteristic?
  var message = Data(), next = -1
  var frames: [Data] = []
  var asked: [String] = []
  var last = 0, askedAt = Date(), watching = false
  // One after the other. The last four are answered by the main loop, which can take a while.
  let questions = [
    #""op":"ping""#, #""op":"info""#, #""op":"status""#, #""op":"last""#, #""op":"nonsense""#,
    #""op":"devices""#, #""op":"catalog""#, #""op":"get","name":"timezone""#, #""op":"get","name":"no-such-name""#,
  ]

  func start() { central = CBCentralManager(delegate: self, queue: .main) }

  func centralManagerDidUpdateState(_ central: CBCentralManager) {
    switch central.state {
    case .poweredOn:
      say("looking for a device. Hold its button for 3 seconds")
      central.scanForPeripherals(withServices: [service])
      DispatchQueue.main.asyncAfter(deadline: .now() + wait) { if self.device == nil { end("no device found in \(Int(wait)) seconds", 2) } }
    case .unauthorized: end("macOS doesn't allow Bluetooth for this program: System Settings, Privacy & Security, Bluetooth", 3)
    case .poweredOff: say("Bluetooth is off on this Mac")
    default: say("Bluetooth state \(central.state.rawValue)")
    }
  }

  func centralManager(_ central: CBCentralManager, didDiscover found: CBPeripheral, advertisementData data: [String: Any], rssi: NSNumber) {
    let maker = data[CBAdvertisementDataManufacturerDataKey] as? Data
    let name = data[CBAdvertisementDataLocalNameKey] as? String ?? found.name ?? "without a name"
    // The nonce comes with the scan response, so the first answer may lack it.
    guard device == nil, let maker, maker.count == 10, maker[0] == 0xFF, maker[1] == 0xFF else { return }
    say("found \"\(name)\", signal \(rssi), nonce \(maker.suffix(8).map { String(format: "%02x", $0) }.joined())")
    device = found
    found.delegate = self
    central.stopScan()
    central.connect(found)
  }

  func centralManager(_ central: CBCentralManager, didConnect device: CBPeripheral) {
    say("connected. macOS asks for the six digits now. Bluetooth gives up after 30 seconds")
    device.discoverServices([service])
  }
  func centralManager(_ central: CBCentralManager, didFailToConnect device: CBPeripheral, error: Error?) {
    end("could not connect: \(error?.localizedDescription ?? "no reason given")", 4)
  }
  func centralManager(_ central: CBCentralManager, didDisconnectPeripheral device: CBPeripheral, error: Error?) {
    end("the link closed: \(error?.localizedDescription ?? "as asked")", last > questions.count ? 0 : 5)
  }

  func peripheral(_ device: CBPeripheral, didDiscoverServices error: Error?) {
    guard let found = device.services?.first(where: { $0.uuid == service }) else { end("the service is missing", 6) }
    device.discoverCharacteristics([toDevice, toPhone], for: found)
  }
  func peripheral(_ device: CBPeripheral, didDiscoverCharacteristicsFor found: CBService, error: Error?) {
    write = found.characteristics?.first { $0.uuid == toDevice }
    guard write != nil, let notify = found.characteristics?.first(where: { $0.uuid == toPhone })
    else { end("a characteristic is missing", 6) }
    device.setNotifyValue(true, for: notify)
  }
  func peripheral(_ device: CBPeripheral, didUpdateNotificationStateFor c: CBCharacteristic, error: Error?) {
    if let error { end("no pairing: \(error.localizedDescription)", 7) }
    say("paired. \(size) bytes in a frame")
    ask()
  }

  /// CoreBluetooth cuts longer writes itself, and the device ignores those.
  var size: Int { min(device!.maximumWriteValueLength(for: .withoutResponse), 244) }

  func ask() {
    guard last < questions.count else { return follow() }
    send(questions[last])
  }
  func send(_ question: String) {
    last += 1
    askedAt = Date()
    let text = "{\"id\":\(last),\(question)}"
    say("-> \(text)")
    let all = Data(text.utf8), room = size - 1, count = max(1, (all.count + room - 1) / room)
    frames = (0..<count).map { i in
      let head = UInt8(i & 0x3F) | (i == 0 ? 0x80 : 0) | (i == count - 1 ? 0x40 : 0)
      return Data([head]) + all[(i * room)..<min(all.count, (i + 1) * room)]
    }
    push()
  }
  func push() { if !frames.isEmpty { device!.writeValue(frames.removeFirst(), for: write!, type: .withResponse) } }
  func peripheral(_ device: CBPeripheral, didWriteValueFor c: CBCharacteristic, error: Error?) {
    if let error { end("a write was refused: \(error.localizedDescription)", 8) }
    push()
  }

  func peripheral(_ device: CBPeripheral, didUpdateValueFor c: CBCharacteristic, error: Error?) {
    guard let frame = c.value, let head = frame.first else { return }
    let count = Int(head & 0x3F)
    if head & 0x80 != 0 { message = Data(); next = 0 }
    guard next == count else { if next >= 0 { say("!! a frame is missing") }; next = -1; return }
    message.append(frame.dropFirst())
    next = (count + 1) & 0x3F
    if head & 0x40 != 0 { next = -1; got(message) }
  }

  func got(_ data: Data) {
    let text = String(decoding: data, as: UTF8.self)
    guard let said = try? JSONSerialization.jsonObject(with: data) as? [String: Any] else { return say("!! not JSON: \(text)") }
    let took = String(format: "%.2f s", Date().timeIntervalSince(askedAt))
    if let event = said["ev"] as? String { return say("<- \(event): \(text.prefix(400))") }
    say("<- after \(took), \(data.count) bytes: \(text.prefix(1500))")
    if said["id"] as? Int == last, said["pending"] == nil, !watching { ask() }
  }

  /// Payloads and log lines while the device goes on publishing, with a question now and then.
  func follow() {
    watching = true
    send(#""op":"watch","on":true,"logs":true"#)
    let ask = Timer.scheduledTimer(withTimeInterval: 25, repeats: true) { _ in self.send(#""op":"status""#) }
    DispatchQueue.main.asyncAfter(deadline: .now() + watch) {
      ask.invalidate()
      self.send(#""op":"bye""#)
      DispatchQueue.main.asyncAfter(deadline: .now() + 5) { end("the device didn't close the link itself", 9) }
    }
  }
}

let check = Check()
check.start()
RunLoop.main.run()
