/*******************************************************************************
 *  @file: app_config.h
 *
 *  @brief: Configuration of the no-OS AD9361 driver. The driver includes this
 *  file. It replaces the app_config.h of the no-OS example project.
*******************************************************************************/
#ifndef APP_CONFIG_H_
#define APP_CONFIG_H_

/* The driver selects the split gain table at runtime. */
#define HAVE_SPLIT_GAIN_TABLE   1

/* The Kconfig choice AD9361_NOOS_DEVICE selects the device. dev_sel of the
   initial parameters must select the same device. */
#if defined(CONFIG_AD9361_NOOS_DEVICE_AD9361)
#define AD9361_DEVICE           1
#else
#define AD9361_DEVICE           0
#endif

#if defined(CONFIG_AD9361_NOOS_DEVICE_AD9364)
#define AD9364_DEVICE           1
#else
#define AD9364_DEVICE           0
#endif

#if defined(CONFIG_AD9361_NOOS_DEVICE_AD9363A)
#define AD9363A_DEVICE          1
#else
#define AD9363A_DEVICE          0
#endif

#if defined(CONFIG_AD9361_NOOS_VERBOSE)
#define HAVE_VERBOSE_MESSAGES
#endif

#if defined(CONFIG_AD9361_NOOS_DEBUG)
#define HAVE_DEBUG_MESSAGES
#endif

#endif
