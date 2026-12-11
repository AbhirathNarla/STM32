#include "lora.h"
#include "main.h"
#include "stm32wlxx_hal.h"
#include "stm32wlxx_hal_subghz.h"
#include <string.h>

extern SUBGHZ_HandleTypeDef hsubghz;

#define LORA_FREQ_HZ          866000000UL
#define LORA_TX_POWER_REG     0x16        /* paired with HP-PA config, gives +14 dBm */
#define LORA_TX_RAMP          0x04        /* 200 us */
#define LORA_SF               8
#define LORA_BW               4           /* 125 kHz */
#define LORA_CR               4           /* 4/8 — burst-error robust */
#define LORA_LDRO             0
#define LORA_PREAMBLE_LEN     8
#define LORA_SYNC_MSB         0x14
#define LORA_SYNC_LSB         0x24

#define REG_LORA_SYNC_MSB     0x0740U
#define REG_LORA_SYNC_LSB     0x0741U
#define REG_RX_GAIN           0x08ACU
#define RX_GAIN_BOOSTED       0x96U

#define IRQ_ALL_MASK          0x03FFU

#define RX_BUF_MAX            255

static volatile bool      s_rx_ready  = false;
static volatile bool      s_crc_err   = false;
static volatile uint8_t   s_rx_buf[RX_BUF_MAX];
static volatile uint8_t   s_rx_len    = 0;
static volatile int8_t    s_rx_rssi   = 0;
static volatile int8_t    s_rx_snr    = 0;
static volatile bool      s_tx_done   = false;

static void rf_sw_off(void)
{
  HAL_GPIO_WritePin(GPIOA, RF_CTRL1_Pin | RF_CTRL2_Pin, GPIO_PIN_RESET);
}
static void rf_sw_rx(void)
{
  HAL_GPIO_WritePin(GPIOA, RF_CTRL2_Pin, GPIO_PIN_RESET);
  HAL_GPIO_WritePin(GPIOA, RF_CTRL1_Pin, GPIO_PIN_SET);
}
static void rf_sw_tx(void)
{
  HAL_GPIO_WritePin(GPIOA, RF_CTRL1_Pin, GPIO_PIN_RESET);
  HAL_GPIO_WritePin(GPIOA, RF_CTRL2_Pin, GPIO_PIN_SET);
}

static void cmd_set(SUBGHZ_RadioSetCmd_t op, uint8_t *p, uint16_t n)
{
  HAL_SUBGHZ_ExecSetCmd(&hsubghz, op, p, n);
}
static void cmd_get(SUBGHZ_RadioGetCmd_t op, uint8_t *p, uint16_t n)
{
  HAL_SUBGHZ_ExecGetCmd(&hsubghz, op, p, n);
}
static void wreg(uint16_t addr, uint8_t val)
{
  HAL_SUBGHZ_WriteRegisters(&hsubghz, addr, &val, 1);
}

static void set_standby_rc(void)
{
  uint8_t p = 0x00;
  cmd_set(RADIO_SET_STANDBY, &p, 1);
}

static void set_regulator_ldo(void)
{
  uint8_t p = 0x00;
  cmd_set(RADIO_SET_REGULATORMODE, &p, 1);
}

static void set_packet_type_lora(void)
{
  uint8_t p = 0x01;
  cmd_set(RADIO_SET_PACKETTYPE, &p, 1);
}

static void set_rf_freq(uint32_t hz)
{
  /* freqReg = freq_hz * 2^25 / 32_000_000 */
  uint64_t freq = ((uint64_t)hz << 25) / 32000000ULL;
  uint8_t p[4] = {
    (uint8_t)((freq >> 24) & 0xFF),
    (uint8_t)((freq >> 16) & 0xFF),
    (uint8_t)((freq >>  8) & 0xFF),
    (uint8_t)( freq        & 0xFF),
  };
  cmd_set(RADIO_SET_RFFREQUENCY, p, 4);
}

static void calibrate_image_for(uint32_t hz)
{
  uint8_t p[2];
  if      (hz >= 902000000UL) { p[0] = 0xE1; p[1] = 0xE9; }
  else if (hz >= 863000000UL) { p[0] = 0xD7; p[1] = 0xDB; }
  else if (hz >= 779000000UL) { p[0] = 0xC1; p[1] = 0xC5; }
  else if (hz >= 470000000UL) { p[0] = 0x75; p[1] = 0x81; }
  else                        { p[0] = 0x6B; p[1] = 0x6F; }
  cmd_set(RADIO_CALIBRATEIMAGE, p, 2);
}

static void set_pa_config_hp_14dbm(void)
{
  /* paDutyCycle, hpMax, deviceSel(0=HP), paLut(must be 1). AN5457 Table 5: +14 dBm. */
  uint8_t p[4] = { 0x02, 0x02, 0x00, 0x01 };
  cmd_set(RADIO_SET_PACONFIG, p, 4);
}

static void set_tx_params(uint8_t pwr_reg, uint8_t ramp)
{
  uint8_t p[2] = { pwr_reg, ramp };
  cmd_set(RADIO_SET_TXPARAMS, p, 2);
}

static void set_buffer_base(uint8_t tx_off, uint8_t rx_off)
{
  uint8_t p[2] = { tx_off, rx_off };
  cmd_set(RADIO_SET_BUFFERBASEADDRESS, p, 2);
}

static void set_mod_params_lora(void)
{
  uint8_t p[4] = { LORA_SF, LORA_BW, LORA_CR, LORA_LDRO };
  cmd_set(RADIO_SET_MODULATIONPARAMS, p, 4);
}

static void set_packet_params_lora(uint8_t payload_len)
{
  uint8_t p[6] = {
    (uint8_t)(LORA_PREAMBLE_LEN >> 8),
    (uint8_t)(LORA_PREAMBLE_LEN & 0xFF),
    0x00,            /* variable length header */
    payload_len,
    0x01,            /* CRC on */
    0x00,            /* IQ standard */
  };
  cmd_set(RADIO_SET_PACKETPARAMS, p, 6);
}

static void set_dio_irq(uint16_t mask)
{
  /* irqMask, dio1Mask, dio2Mask, dio3Mask. STM32WL only has DIO1. */
  uint8_t p[8] = {
    (uint8_t)(mask >> 8), (uint8_t)(mask & 0xFF),
    (uint8_t)(mask >> 8), (uint8_t)(mask & 0xFF),
    0x00, 0x00,
    0x00, 0x00,
  };
  cmd_set(RADIO_CFG_DIOIRQ, p, 8);
}

static void clear_irq_all(void)
{
  uint8_t p[2] = { (uint8_t)(IRQ_ALL_MASK >> 8), (uint8_t)(IRQ_ALL_MASK & 0xFF) };
  cmd_set(RADIO_CLR_IRQSTATUS, p, 2);
}

static void set_sync_word_lora(void)
{
  wreg(REG_LORA_SYNC_MSB, LORA_SYNC_MSB);
  wreg(REG_LORA_SYNC_LSB, LORA_SYNC_LSB);
}

void lora_init(void)
{
  rf_sw_off();
  set_standby_rc();
  set_regulator_ldo();
  set_packet_type_lora();
  set_rf_freq(LORA_FREQ_HZ);
  calibrate_image_for(LORA_FREQ_HZ);
  /* RX boost: +3 dB sensitivity. Retained as long as we don't enter sleep. */
  wreg(REG_RX_GAIN, RX_GAIN_BOOSTED);
  set_pa_config_hp_14dbm();
  set_tx_params(LORA_TX_POWER_REG, LORA_TX_RAMP);
  set_buffer_base(0, 0);
  set_mod_params_lora();
  set_packet_params_lora(0xFF);
  set_sync_word_lora();
  set_dio_irq(SUBGHZ_IT_TX_CPLT | SUBGHZ_IT_RX_CPLT |
              SUBGHZ_IT_CRC_ERROR | SUBGHZ_IT_RX_TX_TIMEOUT);
  clear_irq_all();
}

void lora_send(const uint8_t *buf, uint8_t len)
{
  s_tx_done = false;
  set_standby_rc();
  rf_sw_off();
  clear_irq_all();
  set_buffer_base(0, 0);
  set_packet_params_lora(len);
  HAL_SUBGHZ_WriteBuffer(&hsubghz, 0, (uint8_t *)buf, len);

  rf_sw_tx();

  /* SetTx timeout = 0 means no timeout (TxDone or never). */
  uint8_t p[3] = { 0x00, 0x00, 0x00 };
  cmd_set(RADIO_SET_TX, p, 3);

  uint32_t t0 = HAL_GetTick();
  while (!s_tx_done) {
    if ((HAL_GetTick() - t0) > 5000U) break;
  }

  rf_sw_off();
  set_standby_rc();
}

void lora_recv_start(void)
{
  s_rx_ready = false;
  s_crc_err  = false;
  set_standby_rc();
  rf_sw_off();
  clear_irq_all();
  set_buffer_base(0, 0);
  set_packet_params_lora(0xFF);

  rf_sw_rx();

  /* timeout = 0xFFFFFF: continuous RX */
  uint8_t p[3] = { 0xFF, 0xFF, 0xFF };
  cmd_set(RADIO_SET_RX, p, 3);
}

bool lora_recv_poll(uint8_t *out, uint8_t out_size,
                    uint8_t *out_len, int8_t *out_rssi_dbm, int8_t *out_snr_db)
{
  if (!s_rx_ready) return false;
  __disable_irq();
  uint8_t n = s_rx_len;
  if (n > out_size) n = out_size;
  memcpy(out, (const void *)s_rx_buf, n);
  *out_len      = n;
  *out_rssi_dbm = s_rx_rssi;
  *out_snr_db   = s_rx_snr;
  s_rx_ready    = false;
  __enable_irq();
  return true;
}

bool lora_crc_err_poll(void)
{
  if (!s_crc_err) return false;
  s_crc_err = false;
  return true;
}

void HAL_SUBGHZ_TxCpltCallback(SUBGHZ_HandleTypeDef *h)
{
  (void)h;
  s_tx_done = true;
}

void HAL_SUBGHZ_RxCpltCallback(SUBGHZ_HandleTypeDef *h)
{
  if ((h->ErrorCode & HAL_SUBGHZ_ERROR_CRC_MISMATCH) != 0U) {
    h->ErrorCode &= ~HAL_SUBGHZ_ERROR_CRC_MISMATCH;
    s_crc_err = true;
    return;
  }

  uint8_t st[2];
  cmd_get(RADIO_GET_RXBUFFERSTATUS, st, 2);
  uint8_t pl  = st[0];
  uint8_t off = st[1];
  if (pl > RX_BUF_MAX) pl = RX_BUF_MAX;

  HAL_SUBGHZ_ReadBuffer(h, off, (uint8_t *)s_rx_buf, pl);
  s_rx_len = pl;

  uint8_t ps[3];
  cmd_get(RADIO_GET_PACKETSTATUS, ps, 3);
  s_rx_rssi = (int8_t)-(ps[0] / 2);
  s_rx_snr  = (int8_t)(((int8_t)ps[1]) / 4);

  s_rx_ready = true;
}

void HAL_SUBGHZ_CRCErrorCallback(SUBGHZ_HandleTypeDef *h)
{
  (void)h;
  s_crc_err = true;
}

void HAL_SUBGHZ_RxTxTimeoutCallback(SUBGHZ_HandleTypeDef *h)
{
  (void)h;
}
