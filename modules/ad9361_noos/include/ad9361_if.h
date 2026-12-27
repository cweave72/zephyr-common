/*******************************************************************************
 *  @file: ad9361_if.h
 *
 *  @brief: Control interface of the RFIC.
 *
 *  This file is the only interface of the RFIC for an application. The layer
 *  owns the no-OS driver and the FPGA peripheral (ad9361_periph). Do not call
 *  them directly. A mutex protects them, thus each thread can call the
 *  functions. Do not call the functions from an ISR.
 *
 *  Call ad9361_if_init() one time, then ad9361_if_configure().
 *
 *  If an SPI transfer fails, each function returns -EIO.
*******************************************************************************/
#ifndef AD9361_IF_H
#define AD9361_IF_H

#include <stdint.h>
#include <stdbool.h>
#include "fpga_reg.h"

/** @brief Number of RX channels and of TX channels of the RFIC. */
#define AD9361_IF_NUM_CH    2

/** @brief Value of ctrl_out_pointer for the over-range flags. */
#define AD9361_IF_CTRL_OUT_OVERRANGE    0x03

/** @brief LTE bandwidth modes. */
typedef enum ad9361_if_bw_t
{
    AD9361_IF_BW_NONE = 0,      /**< Not a valid setting. */
    AD9361_IF_BW_1M4,           /**< 1.4 MHz, 1.92 MSPS. */
    AD9361_IF_BW_3M,            /**< 3 MHz, 3.84 MSPS. */
    AD9361_IF_BW_5M,            /**< 5 MHz, 7.68 MSPS. */
    AD9361_IF_BW_10M,           /**< 10 MHz, 15.36 MSPS. */
    AD9361_IF_BW_15M,           /**< 15 MHz, 23.04 MSPS. */
    AD9361_IF_BW_20M,           /**< 20 MHz, 30.72 MSPS. */
    AD9361_IF_BW_NUM
} ad9361_if_bw_t;

/** @brief RX gain modes. The values are the same as in the driver. */
typedef enum ad9361_if_gain_mode_t
{
    AD9361_IF_GAIN_MANUAL = 0,
    AD9361_IF_GAIN_FAST_ATTACK,
    AD9361_IF_GAIN_SLOW_ATTACK,
    AD9361_IF_GAIN_HYBRID,
    AD9361_IF_GAIN_NUM
} ad9361_if_gain_mode_t;

/** @brief Calibrations that ad9361_if_calibrate() can start. */
typedef enum ad9361_if_cal_t
{
    AD9361_IF_CAL_TX_QUAD = 0,  /**< TX quadrature and TX LO leakage. */
    AD9361_IF_CAL_RF_DC         /**< RX RF DC offset. */
} ad9361_if_cal_t;

/** @brief Result of the last calibration. */
typedef enum ad9361_if_cal_result_t
{
    AD9361_IF_CAL_NOT_RUN = 0,
    AD9361_IF_CAL_OK,
    AD9361_IF_CAL_FAILED
} ad9361_if_cal_result_t;

/** @brief Test signals. */
typedef enum ad9361_if_signal_t
{
    AD9361_IF_TEST_OFF = 0,
    AD9361_IF_TEST_PRBS,
    AD9361_IF_TEST_TONE
} ad9361_if_signal_t;

/** @brief Settings of ad9361_if_configure(). */
typedef struct ad9361_if_cfg_t
{
    bool two_rx_two_tx;         /**< true: 2R2T. false: 1R1T. */
    uint8_t rx_channel;         /**< RX channel in 1R1T: 0 = RX1, 1 = RX2. */
    uint8_t tx_channel;         /**< TX channel in 1R1T: 0 = TX1, 1 = TX2. */
    bool tdd;                   /**< true: TDD. false: FDD. */
    ad9361_if_bw_t bandwidth;   /**< Bandwidth mode. */
    uint64_t rx_lo_hz;          /**< RX LO frequency. */
    uint64_t tx_lo_hz;          /**< TX LO frequency. */
    int32_t rx_gain_db[AD9361_IF_NUM_CH];       /**< Manual RX gain. */
    uint32_t tx_atten_mdb[AD9361_IF_NUM_CH];    /**< TX attenuation, 0 to
                                                     89750. */
    uint32_t ref_clk_hz;        /**< Measured reference clock of this unit.
                                     0 = nominal value of the devicetree. */
    uint8_t ctrl_out_pointer;   /**< Signals on the CtrlOut pins, 0 to 0x1f:
                                     row of the RFIC register 0x035. See
                                     AD9361_IF_CTRL_OUT_OVERRANGE. */
} ad9361_if_cfg_t;

/** @brief Test signal settings. */
typedef struct ad9361_if_test_t
{
    ad9361_if_signal_t signal;
    uint32_t tone_freq_hz;      /**< Tone frequency. 0 = lowest frequency. */
    int32_t tone_level_db;      /**< Tone level: 0, -6, -12, or -18. */
} ad9361_if_test_t;

/** @brief Delays of the data port. One step is approximately 0.3 ns. */
typedef struct ad9361_if_delays_t
{
    uint8_t rx_clk;             /**< DATA_CLK. */
    uint8_t rx_data;            /**< RX data and RX_FRAME. */
    uint8_t tx_clk;             /**< FB_CLK. */
    uint8_t tx_data;            /**< TX data and TX_FRAME. */
} ad9361_if_delays_t;

/** @brief RX gain of each stage. */
typedef struct ad9361_if_gain_t
{
    int32_t lna_db;
    int32_t mixer_db;
    int32_t tia_db;
    int32_t lpf_db;
    int32_t digital_db;
    int32_t total_db;           /**< Sum of the stages. */
} ad9361_if_gain_t;

/** @brief Status of one RX channel. */
typedef struct ad9361_if_rx_ch_t
{
    bool enabled;               /**< The channel mode uses this channel. */
    ad9361_if_gain_mode_t gain_mode;
    ad9361_if_gain_t gain;
    bool gain_pending;          /**< The RFIC uses the gain when RX turns on. */
    int32_t rssi_mdb;           /**< Not calibrated in dBm. */
    bool lmt_high;              /**< Overload of the LNA, mixer, or TIA. */
    bool adc_high;              /**< Overload of the ADC. The RFIC holds the
                                     two flags until the gain changes or
                                     ad9361_if_clearOverRange(). */
} ad9361_if_rx_ch_t;

/** @brief Over-range flags. Index 0 = RX1, 1 = RX2. */
typedef struct ad9361_if_overrange_t
{
    bool lmt_high[AD9361_IF_NUM_CH];    /**< Overload of the LNA, mixer, or
                                             TIA. */
    bool adc_high[AD9361_IF_NUM_CH];    /**< Overload of the ADC. */
} ad9361_if_overrange_t;

/** @brief Status of one TX channel. */
typedef struct ad9361_if_tx_ch_t
{
    bool enabled;               /**< The channel mode uses this channel. */
    uint32_t atten_mdb;
} ad9361_if_tx_ch_t;

/** @brief Status of the RX path or the TX path. */
typedef struct ad9361_if_path_t
{
    bool on;
    bool pll_locked;
    uint64_t lo_hz;
    bool lo_power;
    uint32_t port;
    ad9361_if_signal_t test;
} ad9361_if_path_t;

/** @brief Status of the calibrations. */
typedef struct ad9361_if_cal_status_t
{
    ad9361_if_cal_result_t rx_cp;       /**< RX charge pump. */
    ad9361_if_cal_result_t tx_cp;       /**< TX charge pump. */
    ad9361_if_cal_result_t rx_filter;   /**< RX baseband filter. */
    ad9361_if_cal_result_t tx_filter;   /**< TX baseband filter. */
    ad9361_if_cal_result_t bb_dc;       /**< RX baseband DC offset. */
    ad9361_if_cal_result_t rf_dc;       /**< RX RF DC offset. */
    ad9361_if_cal_result_t tx_quad;     /**< TX quadrature. */
    ad9361_if_cal_result_t tx_lo_leak;  /**< TX LO leakage. */
    uint64_t rf_dc_hz;                  /**< RX LO of the RF DC calibration. */
    uint64_t tx_quad_hz;                /**< TX LO of the TX calibration. */
} ad9361_if_cal_status_t;

/** @brief Status of the RFIC. */
typedef struct ad9361_if_status_t
{
    bool running;
    bool two_rx_two_tx;
    bool tdd;
    bool hdl_pins;              /**< The HDL controls RX on and TX on. */
    uint8_t ensm_state;         /**< State code of the chip. */
    bool bbpll_locked;
    bool mmcm_locked;
    uint32_t ref_clk_hz;
    ad9361_if_bw_t bandwidth;
    uint32_t bandwidth_hz;      /**< Bandwidth of the analog filters. */
    uint32_t sample_rate_hz;
    int32_t temperature_mdegc;
    uint32_t spi_errors;        /**< SPI errors since the last start. */
    bool loopback;
    int32_t gain_min_db;        /**< Gain range at the RX LO frequency. */
    int32_t gain_max_db;
    ad9361_if_path_t rx;
    ad9361_if_path_t tx;
    ad9361_if_rx_ch_t rx_ch[AD9361_IF_NUM_CH];
    ad9361_if_tx_ch_t tx_ch[AD9361_IF_NUM_CH];
    ad9361_if_cal_status_t cal;
} ad9361_if_status_t;

/******************************************************************************
    [docexport ad9361_if_init]
*//**
    @brief Initializes the FPGA peripheral of the RFIC. This layer then owns the
    peripheral: do not call the functions of ad9361_periph. Call this function
    before the other functions.
    @param[in] reg  Initialized fpga_reg_t object of the peripheral. The object
    must stay valid.
    @return 0 on success. -EINVAL if reg is not valid. -EBUSY if the RFIC
    operates. Other negative errno from the peripheral.
******************************************************************************/
int
ad9361_if_init(fpga_reg_t *reg);

/******************************************************************************
    [docexport ad9361_if_configure]
*//**
    @brief Resets the RFIC and configures it. RX turns on and TX turns off. The
    gain modes, the RF ports, the data delays, and the pin source stay. The
    test signals and the loopback turn off. The start interrupts RX for
    approximately 0.35 s. To change one setting without a restart, use its
    function, for example ad9361_if_setRxLo().
    @param[in] cfg  Settings. The function replaces all settings.
    @return 0 on success. -EINVAL if a setting is out of range, -ENOTSUP if the
    device does not have the channel. After these two errors, the RFIC does not
    change. -ENODEV if ad9361_if_init() is not complete. Other negative errno if
    the start fails. The RFIC is then stopped.
******************************************************************************/
int
ad9361_if_configure(const ad9361_if_cfg_t *cfg);

/******************************************************************************
    [docexport ad9361_if_stop]
*//**
    @brief Turns TX off, and holds the RFIC in reset.
    @return 0 on success. -ENODEV if the RFIC is stopped.
******************************************************************************/
int
ad9361_if_stop(void);

/******************************************************************************
    [docexport ad9361_if_getCfg]
*//**
    @brief Gets the present settings. While the RFIC is stopped, the function
    gives the last settings.
    @param[out] cfg  Settings.
******************************************************************************/
void
ad9361_if_getCfg(ad9361_if_cfg_t *cfg);

/******************************************************************************
    [docexport ad9361_if_getStatus]
*//**
    @brief Reads the status of the RFIC.
    @param[out] status  Status. While running is false, the other values are 0.
    @return 0 on success, also while the RFIC is stopped. -EIO if an SPI
    transfer fails.
******************************************************************************/
int
ad9361_if_getStatus(ad9361_if_status_t *status);

/******************************************************************************
    [docexport ad9361_if_setRxOn]
*//**
    @brief Turns the receiver on or off. In TDD, RX on turns TX off.
    @param[in] on  true: on. false: off.
    @return 0 on success. -EPERM if the MMCM is not locked or the HDL controls
    the pins. -ENODEV if the RFIC is stopped.
******************************************************************************/
int
ad9361_if_setRxOn(bool on);

/******************************************************************************
    [docexport ad9361_if_setTxOn]
*//**
    @brief Turns the transmitter on or off. In TDD, TX on turns RX off.
    @param[in] on  true: on. false: off.
    @return 0 on success. -EPERM if the MMCM is not locked or the HDL controls
    the pins. -ENODEV if the RFIC is stopped.
******************************************************************************/
int
ad9361_if_setTxOn(bool on);

/******************************************************************************
    [docexport ad9361_if_setHdlPins]
*//**
    @brief Selects the source of the ENABLE and TXNRX pins of the RFIC.
    @param[in] hdl  true: the HDL ports. false: ad9361_if_setRxOn() and
    ad9361_if_setTxOn(). TX is then off.
    @return 0 on success. -EPERM if the MMCM is not locked. -ENODEV if the RFIC
    is stopped.
******************************************************************************/
int
ad9361_if_setHdlPins(bool hdl);

/******************************************************************************
    [docexport ad9361_if_setRxLo]
*//**
    @brief Sets the RX LO frequency. If the gain range at the new frequency does
    not contain the RX gain, the function uses the nearest gain.
    @param[in] freq_hz  LO frequency.
    @param[out] actual_hz  LO frequency of the RFIC.
    @return 0 on success. -EINVAL if the frequency is out of range. -EIO if the
    PLL does not lock. -ENODEV if the RFIC is stopped.
******************************************************************************/
int
ad9361_if_setRxLo(uint64_t freq_hz, uint64_t *actual_hz);

/******************************************************************************
    [docexport ad9361_if_setTxLo]
*//**
    @brief Sets the TX LO frequency. If the last TX quadrature calibration was
    more than 100 MHz away, the function does the calibration again. The status
    shows the result.
    @param[in] freq_hz  LO frequency.
    @param[out] actual_hz  LO frequency of the RFIC.
    @return 0 on success. -EINVAL if the frequency is out of range. -EIO if the
    PLL does not lock. -ENODEV if the RFIC is stopped.
******************************************************************************/
int
ad9361_if_setTxLo(uint64_t freq_hz, uint64_t *actual_hz);

/******************************************************************************
    [docexport ad9361_if_setLoPower]
*//**
    @brief Turns the power of an LO on or off.
    @param[in] tx  true: TX LO. false: RX LO.
    @param[in] on  true: on. false: off.
    @return 0 on success. -ENODEV if the RFIC is stopped.
******************************************************************************/
int
ad9361_if_setLoPower(bool tx, bool on);

/******************************************************************************
    [docexport ad9361_if_setRxGain]
*//**
    @brief Sets the RX gain.
    @param[in] ch  Channel: 0 = RX1, 1 = RX2.
    @param[in] gain_db  Gain.
    @param[out] pending  true if the RFIC uses the gain when RX turns on.
    @return 0 on success. -EINVAL if the gain is out of range or the channel is
    not in use. -EOPNOTSUPP if the gain mode is not manual. -ENODEV if the RFIC
    is stopped.
******************************************************************************/
int
ad9361_if_setRxGain(uint8_t ch, int32_t gain_db, bool *pending);

/******************************************************************************
    [docexport ad9361_if_setRxGainMode]
*//**
    @brief Sets the RX gain mode. The manual mode uses the last manual gain.
    @param[in] ch  Channel: 0 = RX1, 1 = RX2.
    @param[in] mode  Gain mode.
    @return 0 on success. -EINVAL if the mode is incorrect or the channel is not
    in use. -ENODEV if the RFIC is stopped.
******************************************************************************/
int
ad9361_if_setRxGainMode(uint8_t ch, ad9361_if_gain_mode_t mode);

/******************************************************************************
    [docexport ad9361_if_clearOverRange]
*//**
    @brief Clears the over-range flags of an RX channel. A flag comes back
    immediately if the overload continues.
    @param[in] ch  Channel: 0 = RX1, 1 = RX2.
    @return 0 on success. -EINVAL if the channel is not in use. -EIO if an SPI
    transfer fails. -ENODEV if the RFIC is stopped.
******************************************************************************/
int
ad9361_if_clearOverRange(uint8_t ch);

/******************************************************************************
    [docexport ad9361_if_getOverRange]
*//**
    @brief Reads the over-range flags from the CtrlOut pins of the RFIC. This is
    faster than ad9361_if_getStatus(): without the clear, it uses no SPI and
    does not wait for the other functions of this layer, for example a
    calibration. Do not call it from an ISR.
    @param[out] flags  Flags. A channel that is not in use has no flags. Does
    not change if the read fails.
    @param[in] clear  true: clear the flags of each channel that has a flag. The
    function then waits for the other functions. If only the clear fails, flags
    has the values of the read.
    @return 0 on success. -ENOTSUP if ctrl_out_pointer is not
    AD9361_IF_CTRL_OUT_OVERRANGE. -EIO if a transfer fails. -ENODEV if the RFIC
    is stopped.
    @note The function does not find a change of the register 0x035 with
    ad9361_if_writeReg().
******************************************************************************/
int
ad9361_if_getOverRange(ad9361_if_overrange_t *flags, bool clear);

/******************************************************************************
    [docexport ad9361_if_setTxAtten]
*//**
    @brief Sets the TX attenuation.
    @param[in] ch  Channel: 0 = TX1, 1 = TX2.
    @param[in] atten_mdb  Attenuation, 0 to 89750. The function rounds it to a
    multiple of 250.
    @param[out] actual_mdb  Attenuation of the RFIC.
    @return 0 on success. -EINVAL if the attenuation is out of range or the
    channel is not in use. -ENODEV if the RFIC is stopped.
******************************************************************************/
int
ad9361_if_setTxAtten(uint8_t ch, uint32_t atten_mdb, uint32_t *actual_mdb);

/******************************************************************************
    [docexport ad9361_if_setRxPort]
*//**
    @brief Sets the RX port of the two channels.
    @param[in] port  Port number of the driver, 0 to 11. 0 = A balanced.
    @return 0 on success. -EINVAL if the port is out of range. -ENODEV if the
    RFIC is stopped.
******************************************************************************/
int
ad9361_if_setRxPort(uint32_t port);

/******************************************************************************
    [docexport ad9361_if_setTxPort]
*//**
    @brief Sets the TX port of the two channels.
    @param[in] port  0 = A, 1 = B.
    @return 0 on success. -EINVAL if the port is out of range. -ENODEV if the
    RFIC is stopped.
******************************************************************************/
int
ad9361_if_setTxPort(uint32_t port);

/******************************************************************************
    [docexport ad9361_if_setBandwidth]
*//**
    @brief Sets the bandwidth mode: the sample rate, the clocks, the FIR filters,
    and the analog bandwidth of RX and TX. TX is off during the change. TX stays
    off if the MMCM does not lock with the new rate.
    @param[in] mode  Bandwidth mode.
    @return 0 on success. -EINVAL if the mode is incorrect. -ENODEV if the RFIC
    is stopped. Other negative errno from the driver.
******************************************************************************/
int
ad9361_if_setBandwidth(ad9361_if_bw_t mode);

/******************************************************************************
    [docexport ad9361_if_calibrate]
*//**
    @brief Does a calibration.
    @param[in] cal  Calibration.
    @return 0 on success. -EINVAL if cal is incorrect. -EPERM if the LO has no
    power. -EIO if the calibration fails. -ENODEV if the RFIC is stopped.
******************************************************************************/
int
ad9361_if_calibrate(ad9361_if_cal_t cal);

/******************************************************************************
    [docexport ad9361_if_setTestSignal]
*//**
    @brief Replaces the RX or TX samples with a test signal. A test signal of one
    path turns off the test signal of the other path.
    @param[in] tx  true: TX path. false: RX path.
    @param[in,out] test  Test signal. The function writes the actual values.
    @return 0 on success. -EINVAL if a value is out of range. -ENODEV if the
    RFIC is stopped.
******************************************************************************/
int
ad9361_if_setTestSignal(bool tx, ad9361_if_test_t *test);

/******************************************************************************
    [docexport ad9361_if_setLoopback]
*//**
    @brief Connects the TX data to the RX data in the RFIC.
    @param[in] on  true: on. false: off.
    @return 0 on success. -ENODEV if the RFIC is stopped.
******************************************************************************/
int
ad9361_if_setLoopback(bool on);

/******************************************************************************
    [docexport ad9361_if_setDelays]
*//**
    @brief Sets the delays of the data port.
    @param[in] delays  Delays, 0 to 15.
    @return 0 on success. -EINVAL if a delay is out of range. -ENODEV if the
    RFIC is stopped.
******************************************************************************/
int
ad9361_if_setDelays(const ad9361_if_delays_t *delays);

/******************************************************************************
    [docexport ad9361_if_getDelays]
*//**
    @brief Reads the delays of the data port.
    @param[out] delays  Delays.
    @return 0 on success. -ENODEV if the RFIC is stopped.
******************************************************************************/
int
ad9361_if_getDelays(ad9361_if_delays_t *delays);

/******************************************************************************
    [docexport ad9361_if_readRegs]
*//**
    @brief Reads consecutive registers of the RFIC.
    @param[in] addr  First address, 0 to 0x3ff.
    @param[out] data  Values.
    @param[in] num  Number of registers.
    @return 0 on success. -EINVAL if an address is out of range. -EIO if an SPI
    transfer fails. -ENODEV if the RFIC is stopped.
******************************************************************************/
int
ad9361_if_readRegs(uint32_t addr, uint8_t *data, uint32_t num);

/******************************************************************************
    [docexport ad9361_if_writeReg]
*//**
    @brief Writes one register of the RFIC and reads it back. The driver does not
    know about the change. ad9361_if_configure() removes it.
    @param[in] addr  Address, 0 to 0x3ff.
    @param[in] value  New value.
    @param[out] actual  Value that the register returns.
    @return 0 on success. -EINVAL if the address is out of range. -EIO if an SPI
    transfer fails. -ENODEV if the RFIC is stopped.
******************************************************************************/
int
ad9361_if_writeReg(uint32_t addr, uint8_t value, uint8_t *actual);
#endif
