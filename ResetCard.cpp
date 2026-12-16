// Factory reset takes exclusive control of the FeatherWing SD slot. The caller
// restarts afterwards. Normal mount, upgrade and recovery never call this path.
#include <Arduino.h>
#include <memory>
#include <new>
#include <SD.h>
#include <SPI.h>
#include <driver/sdspi_host.h>
#include <esp_heap_caps.h>
#include <sdmmc_cmd.h>
#include <ff.h>
#include <diskio_impl.h>
#include <diskio_sdmmc.h>
#include "BoardConfig.h"
#include "LoopWatchdog.h"

namespace {
constexpr unsigned sectorsPerWrite=16;
constexpr size_t blockBytes=sectorsPerWrite*512;

bool sdOK(const char* step,esp_err_t result) {
  if (result==ESP_OK) return true;
  Serial.printf("[RESET] %s: %s\n",step,esp_err_to_name(result));
  return false;
}

// Some cards decline a whole-card erase. Overwrite every addressable sector
// on the same card before allowing its raw filesystem to be exported again.
bool overwriteCard(sdmmc_card_t& card) {
  std::unique_ptr<uint8_t,decltype(&heap_caps_free)> zeros(
      static_cast<uint8_t*>(heap_caps_calloc(1,blockBytes,MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL)),heap_caps_free);
  if (!zeros) { Serial.println("[RESET] No SD overwrite buffer"); return false; }
  for (size_t first=0; first<card.csd.capacity;) {
    const size_t count=std::min<size_t>(sectorsPerWrite,card.csd.capacity-first);
    if (!sdOK("SD overwrite",sdmmc_write_sectors(&card,zeros.get(),first,count))) return false;
    am1::loopProgress();
    first+=count;
    if (first%1024==0) delay(1);
  }
  return true;
}

bool eraseAndFormat(sdmmc_host_t& host) {
  // FATFS can contain a 4 KiB sector cache on this core. Keep it off the
  // 8 KiB loop stack and allocate before issuing any destructive command.
  std::unique_ptr<FATFS> fs(new(std::nothrow) FATFS{});
  if (!fs) { Serial.println("[RESET] No format workspace"); return false; }
  sdmmc_card_t card{};
  if (!sdOK("SD init",sdmmc_card_init(&host,&card))) return false;
  if (!card.csd.capacity || card.csd.sector_size!=512) {
    Serial.println("[RESET] Unsupported SD geometry");
    return false;
  }
  const auto cid=card.cid;
  // USB export exposes raw sectors, including free space. Erase the complete
  // card before formatting it for its next assignment.
  const auto erase=sdmmc_erase_sectors(&card,0,card.csd.capacity,SDMMC_ERASE_ARG);
  am1::loopProgress();
  if (!sdOK("SD reinit after erase",sdmmc_card_init(&host,&card))) return false;
  if (memcmp(&card.cid,&cid,sizeof(cid))) { Serial.println("[RESET] SD identity changed"); return false; }
  if (!sdOK("SD erase; using overwrite",erase) && !overwriteCard(card)) return false;
  BYTE drive;
  if (!sdOK("FatFs drive",ff_diskio_get_drive(&drive))) return false;
  ff_diskio_register_sdmmc(drive,&card);
  const char path[]={char('0'+drive),':',0};
  const MKFS_PARM options={FM_FAT | FM_FAT32,0,0,0,0};
  // FatFs clears FF_MAX_SS bytes when building the partition table, even on
  // 512-byte media. Its unmounted filesystem already owns a window that size.
  static_assert(sizeof(fs->win) >= FF_MAX_SS, "Format needs the full FatFs sector window");
  am1::loopProgress();
  const FRESULT formatResult=f_mkfs(path,&options,fs->win,sizeof(fs->win));
  if (formatResult!=FR_OK) Serial.printf("[RESET] SD format failed (%d)\n",int(formatResult));
  FRESULT mountResult=FR_NOT_READY;
  if (formatResult==FR_OK) {
    mountResult=f_mount(fs.get(),path,1);
    if (mountResult!=FR_OK) Serial.printf("[RESET] Formatted SD mount failed (%d)\n",int(mountResult));
  }
  f_mount(nullptr,path,0);
  ff_diskio_unregister(drive);
  return mountResult==FR_OK;
}
}

bool eraseInstalledCard() {
  SD.end();
  SPI.end();
  pinMode(board::tftCS,OUTPUT);
  digitalWrite(board::tftCS,HIGH);
  sdmmc_host_t host=SDSPI_HOST_DEFAULT();
  const auto bus=static_cast<spi_host_device_t>(host.slot);
  spi_bus_config_t pins{};
  pins.mosi_io_num=board::spiMOSI;
  pins.miso_io_num=board::spiMISO;
  pins.sclk_io_num=board::spiClock;
  pins.max_transfer_sz=blockBytes;
  pins.quadwp_io_num=pins.quadhd_io_num=-1;
  pins.data4_io_num=pins.data5_io_num=pins.data6_io_num=pins.data7_io_num=-1;
  if (!sdOK("SPI bus init",spi_bus_initialize(bus,&pins,SPI_DMA_CH_AUTO))) return false;
  sdspi_device_config_t device=SDSPI_DEVICE_CONFIG_DEFAULT();
  device.host_id=bus;
  device.gpio_cs=static_cast<gpio_num_t>(board::sdCS);
  sdspi_dev_handle_t handle;
  bool ok=false;
  if (sdOK("SD host init",sdspi_host_init())) {
    if (sdOK("SD device init",sdspi_host_init_device(&device,&handle))) {
      host.slot=handle;
      host.max_freq_khz=4000;
      ok=eraseAndFormat(host);
      sdspi_host_remove_device(handle);
    }
    sdspi_host_deinit();
  }
  spi_bus_free(bus);
  return ok;
}
