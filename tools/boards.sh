# sketch -> board settings (sourced by the other scripts)
fqbn_for() {
  case "$1" in
    obd_logger)    echo "esp32:esp32:esp32s3:CDCOnBoot=cdc,FlashSize=4M,PartitionScheme=default,PSRAM=disabled,USBMode=hwcdc" ;;  # ESP32-S3 Super Mini
    heater_logger) echo "esp32:esp32:esp32:PartitionScheme=default" ;;   # NodeMCU-32S / ESP32-WROOM-32
    fake_elm)      echo "esp32:esp32:esp32:PartitionScheme=default" ;;   # bench tool on any ESP32
    *) echo "unknown sketch $1" >&2; return 1 ;;
  esac
}
