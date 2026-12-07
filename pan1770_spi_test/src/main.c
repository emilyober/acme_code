
#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/drivers/spi.h>
#include <zephyr/drivers/i2c.h>

#include <zephyr/bluetooth/bluetooth.h>
#include <zephyr/bluetooth/gatt.h>

#include <zephyr/sys/printk.h>

#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <stdbool.h>

/*
 * ACME PAN1770 firmware
 *
 * Reads temperature over I2C, sends data over SPI,
 * and sends temperature notifications over BLE.
 *
 * If the TMP117 is unavailable, the program uses
 * a test temperature and the original SPI test pattern.
 *
 * SPI flash storage is not implemented yet.
 */

/* General settings */
#define DEVICE_NAME "PAN1770_ACME"
#define DEVICE_NAME_LEN (sizeof(DEVICE_NAME) - 1)

/* Delay between samples, in milliseconds */
#define SAMPLE_INTERVAL_MS 100

/* SPI and I2C controllers from the Zephyr devicetree */
#define SPI_NODE DT_NODELABEL(spi3)
#define I2C_NODE DT_NODELABEL(i2c0)

static const struct device *spi_dev =
    DEVICE_DT_GET(SPI_NODE);

static const struct device *i2c_dev =
    DEVICE_DT_GET(I2C_NODE);

/* TMP117 I2C address and registers */
#define TMP117_ADDR        0x48
#define TMP117_TEMP_REG    0x00
#define TMP117_CONFIG_REG  0x01
#define TMP117_HIGH_REG    0x02
#define TMP117_LOW_REG     0x03

/* Only the temperature register is used currently */


/* SPI setup: 125 kHz, 8-bit transfers, MSB first */
static const struct spi_config spi_cfg = {
    .frequency = 125000,
    .operation = SPI_WORD_SET(8) | SPI_TRANSFER_MSB,
    .slave = 0,
    .cs = NULL,
};

/* Original SPI test pattern for the oscilloscope */
static uint8_t spi_data[] = {
    0xAA,
    0x55,
    0xAA,
    0x55
};

static struct spi_buf spi_tx_buf = {
    .buf = spi_data,
    .len = sizeof(spi_data),
};

static struct spi_buf_set spi_tx = {
    .buffers = &spi_tx_buf,
    .count = 1,
};


/* -------------------------------------------------
 * BLE setup
 * ------------------------------------------------- */

/* Custom service and characteristic identifiers */
#define BT_UUID_TEMP_SERVICE_VAL \
    BT_UUID_128_ENCODE(0x12345678, 0x1234, 0x5678, \
                       0x1234, 0x56789abcdef0)

#define BT_UUID_TEMP_CHAR_VAL \
    BT_UUID_128_ENCODE(0x12345679, 0x1234, 0x5678, \
                       0x1234, 0x56789abcdef0)

static struct bt_uuid_128 temp_service_uuid =
    BT_UUID_INIT_128(BT_UUID_TEMP_SERVICE_VAL);

static struct bt_uuid_128 temp_char_uuid =
    BT_UUID_INIT_128(BT_UUID_TEMP_CHAR_VAL);

/* Tracks whether the phone subscribed to notifications */
static bool notifications_enabled = false;


/* Called when the phone enables or disables notifications */
static void temp_ccc_changed(
    const struct bt_gatt_attr *attr,
    uint16_t value)
{
    notifications_enabled =
        (value == BT_GATT_CCC_NOTIFY);

    if (notifications_enabled) {
        printk("BLE notifications enabled\n");
    } else {
        printk("BLE notifications disabled\n");
    }
}


/* BLE service containing the temperature characteristic */
BT_GATT_SERVICE_DEFINE(
    temp_service,

    BT_GATT_PRIMARY_SERVICE(
        &temp_service_uuid
    ),

    BT_GATT_CHARACTERISTIC(
        &temp_char_uuid.uuid,
        BT_GATT_CHRC_NOTIFY,
        BT_GATT_PERM_NONE,
        NULL,
        NULL,
        NULL
    ),

    BT_GATT_CCC(
        temp_ccc_changed,
        BT_GATT_PERM_READ |
        BT_GATT_PERM_WRITE
    )
);


/* Advertising information shown to nearby BLE devices */
static const struct bt_data ad[] = {

    BT_DATA_BYTES(
        BT_DATA_FLAGS,
        BT_LE_AD_GENERAL |
        BT_LE_AD_NO_BREDR
    ),

    BT_DATA(
        BT_DATA_NAME_COMPLETE,
        DEVICE_NAME,
        DEVICE_NAME_LEN
    ),
};


/* -------------------------------------------------
 * I2C: Read the TMP117 temperature register
 * ------------------------------------------------- */

/*
 * Reads two bytes from TMP117 register 0x00.
 * Combines them into one signed 16-bit number.
 *
 * Returns 0 if successful or an error code if not.
 */
static int tmp117_read_raw(int16_t *raw)
{
    uint8_t reg = TMP117_TEMP_REG;
    uint8_t data[2];

    int err = i2c_write_read(
        i2c_dev,
        TMP117_ADDR,
        &reg,
        1,
        data,
        2
    );

    if (err) {
        return err;
    }

    /* Combine high and low bytes */
    *raw = (int16_t)(
        ((uint16_t)data[0] << 8) |
        data[1]
    );

    return 0;
}


/* -------------------------------------------------
 * I2C: Convert TMP117 reading to Celsius
 * ------------------------------------------------- */

/*
 * TMP117 resolution is 0.0078125 C per bit.
 *
 * NEW: sensor_ok reports whether the I2C read worked.
 * This lets main() choose between real SPI temperature
 * data and the original SPI test pattern.
 */
static float tmp117_read_temperature(bool *sensor_ok)
{
    int16_t raw;

    int err = tmp117_read_raw(&raw);

    if (err) {
        printk("TMP117 read failed: %d\n", err);

        *sensor_ok = false;

        /* Original fallback while the sensor is absent */
        return 23.50f;
    }

    *sensor_ok = true;

    return raw * 0.0078125f;
}


/* -------------------------------------------------
 * SPI: Original test pattern
 * ------------------------------------------------- */

/*
 * Sends AA 55 AA 55 over SPI.
 * Used when the TMP117 is not responding.
 *
 * This is the original oscilloscope test.
 */
static void fake_flash_store(void)
{
    int err = spi_write(
        spi_dev,
        &spi_cfg,
        &spi_tx
    );

    if (err) {
        printk("SPI write failed: %d\n", err);
    } else {
        printk("SPI sent: AA 55 AA 55\n");
    }
}


/* -------------------------------------------------
 * SPI: Send actual temperature bytes
 * ------------------------------------------------- */

/*
 * Converts Celsius into a signed integer representing
 * hundredths of a degree, then sends it over SPI.
 *
 * Example:
 * 25.00 C -> 2500 -> 0x09 0xC4
 *
 * This only transmits data. It does not store
 * the temperature in flash memory yet.
 */
static void spi_send_temperature(float temperature)
{
    /* Convert Celsius to hundredths of a degree */
    float scaled = temperature * 100.0f;

    /* Round to the nearest hundredth */
    if (scaled >= 0.0f) {
        scaled += 0.5f;
    } else {
        scaled -= 0.5f;
    }

    int16_t temp_int = (int16_t)scaled;

    /* Split the signed 16-bit value into two bytes */
    uint8_t data[2] = {
        (uint8_t)((uint16_t)temp_int >> 8),
        (uint8_t)temp_int
    };

    /* Tell Zephyr which bytes to transmit */
    struct spi_buf tx_buf = {
        .buf = data,
        .len = sizeof(data),
    };

    struct spi_buf_set tx = {
        .buffers = &tx_buf,
        .count = 1,
    };

    /* Send temperature bytes over SPI3 */
    int err = spi_write(
        spi_dev,
        &spi_cfg,
        &tx
    );

    if (err) {
        printk("SPI temperature send failed: %d\n", err);
    } else {
        printk(
            "SPI temperature bytes: %02X %02X\n",
            (unsigned int)data[0],
            (unsigned int)data[1]
        );
    }
}


/* -------------------------------------------------
 * BLE: Send temperature to the phone
 * ------------------------------------------------- */

/*
 * Formats temperature as a text message.
 * Example: TEMP=23.50
 *
 * Sends only when the phone has subscribed.
 *
 * Original BLE formatting is kept unchanged.
 */
static void ble_send_temperature(float temperature)
{
    char message[32];

    int whole = (int)temperature;

    int fraction =
        (int)((temperature - whole) * 100.0f);

    snprintf(
        message,
        sizeof(message),
        "TEMP=%d.%02d",
        whole,
        fraction
    );

    printk(
        "Temperature: %s C\n",
        message
    );

    if (notifications_enabled) {

        int err = bt_gatt_notify(
            NULL,
            &temp_service.attrs[2],
            message,
            strlen(message)
        );

        if (err) {
            printk("BLE notify failed: %d\n", err);
        } else {
            printk("BLE sent: %s\n", message);
        }
    }
}


/* -------------------------------------------------
 * Main program
 * ------------------------------------------------- */

int main(void)
{
    int err;

    printk("\n");
    printk("ACME PAN1770 demo starting\n");

    /* Check that the SPI controller is ready */
    if (!device_is_ready(spi_dev)) {
        printk("SPI3 not ready\n");
        return 0;
    }

    /* Check that the I2C controller is ready */
    if (!device_is_ready(i2c_dev)) {
        printk("I2C0 not ready\n");
        return 0;
    }

    printk("I2C0 ready\n");
    printk("SPI3 ready\n");


    /* Initialize Bluetooth */
    err = bt_enable(NULL);

    if (err) {
        printk("Bluetooth init failed: %d\n", err);
        return 0;
    }

    printk("Bluetooth ready\n");


    /* Start advertising as PAN1770_ACME */
    err = bt_le_adv_start(
        BT_LE_ADV_CONN_FAST_1,
        ad,
        ARRAY_SIZE(ad),
        NULL,
        0
    );

    if (err) {
        printk("Advertising failed: %d\n", err);
        return 0;
    }

    printk("Advertising as %s\n", DEVICE_NAME);


    /* Main sampling loop */
    while (1) {

        bool sensor_ok = false;

        /*
         * 1. Try reading the TMP117 over I2C.
         *    sensor_ok tells us whether it responded.
         */
        float temperature =
            tmp117_read_temperature(&sensor_ok);

        /*
         * 2. Choose what to send over SPI.
         *
         *    Real sensor reading -> temperature bytes
         *    Failed sensor read -> AA 55 AA 55 test pattern
         */
        if (sensor_ok) {
            spi_send_temperature(temperature);
        } else {
            fake_flash_store();
        }

        /*
         * 3. Send temperature over BLE.
         *    Uses 23.50 C if the TMP117 read failed.
         */
        ble_send_temperature(temperature);

        /* 4. Wait before taking the next reading */
        k_sleep(
            K_MSEC(SAMPLE_INTERVAL_MS)
        );
    }

    return 0;
}
