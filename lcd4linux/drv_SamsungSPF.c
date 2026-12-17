/* $Id: drv_SamsungSPF 975 2009-01-18 11:16:20Z michael $
   * $URL: https://ssl.bulix.org/svn/lcd4linux/trunk/drv_SamsungSPF.c $
   *
   * SamsungSPF lcd4linux driver
   *
   * Copyright (C) 2012 Sascha Plazar <sascha@plazar.de>
   * Copyright (C) 2005, 2006, 2007 The LCD4Linux Team <lcd4linux-devel@users.sourceforge.net>
   *
   * This driver is based on playusb.c created on Aug 2, 2010 by Andre Puschmann
   * which is in turn based on code from Grace Woo:
   *    http://web.media.mit.edu/~gracewoo/stuff/picframe
   *
   * This file is part of LCD4Linux.
   *
   * LCD4Linux is free software; you can redistribute it and/or modify
   * it under the terms of the GNU General Public License as published by
   * the Free Software Foundation; either version 2, or (at your option)
   * any later version.
   *
   * LCD4Linux is distributed in the hope that it will be useful,
   * but WITHOUT ANY WARRANTY; without even the implied warranty of
   * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
   * GNU General Public License for more details.
   *
   * You should have received a copy of the GNU General Public License
   * along with this program; if not, write to the Free Software
   * Foundation, Inc., 675 Mass Ave, Cambridge, MA 02139, USA.
   *
   */

/*
   *
   * exported fuctions:
   *
   * struct DRIVER drv_SamsungSPF
   *
   */

#include "config.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <unistd.h>

#include <usb.h>
#include <jpeglib.h>

#include "debug.h"
#include "cfg.h"
#include "qprintf.h"
#include "timer.h"
#include "drv.h"

/* graphic display? */
#include "drv_generic_graphic.h"

// Drivername for verbose output
static char Name[] = "SamsungSPF";

struct SPFdev {
    const char type[64];
    const int vendorID;
    struct {
        const int storageMode;
        const int monitorMode;
    } productID;
    const unsigned int xRes;
    const unsigned int yRes;
};

static struct SPFdev spfDevices[] = {
    {
     .type = "SPF-75H",
     .vendorID = 0x04e8,
     .productID = {0x200e, 0x200f},
     .xRes = 800,
     .yRes = 480,
     },
    {
     .type = "SPF-85H",
     .vendorID = 0x04e8,
     .productID = {0x2012, 0x2013},
     .xRes = 800,
     .yRes = 600,
     },
    {
     .type = "SPF-107H",
     .vendorID = 0x04e8,
     .productID = {0x2035, 0x2036},
     .xRes = 1024,
     .yRes = 600,
     },
};

static int numFrames = sizeof(spfDevices) / sizeof(spfDevices[0]);

struct usb_device *myDev;
usb_dev_handle *myDevHandle;
struct SPFdev *myFrame;

typedef struct {
    unsigned char R, G, B;
} RGB;

static struct {
    RGB *buf;
    int dirty;
    int fbsize;
} image;

static struct {
    unsigned char *buf;
    unsigned long int size;
} jpegImage;

/* The frame may leave Mini Monitor mode when it gets no images, so the last
   image is repeated even if nothing has changed ('Resend', in ms, 0 = off) */
static int resendInterval = 2000;

/* Vendor request 0x06 before every update ('StatusPoll', 0 = off, 1 = on) */
static int statusPoll = 0;

#define MAX_USB_ERRORS 3        /* consecutive errors other than -19 before a USB reset */
#define MAX_BUSY_POLLS 5        /* consecutive "busy" answers before sending anyway */

static int usbErrors = 0;
static int busyPolls = 0;
static long connectedAt = 0;    /* ms, 0 = not connected */
static long lastSent = 0;       /* ms */
static unsigned long framesSent = 0;


static long now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec * 1000L + ts.tv_nsec / 1000000L;
}


/****************************************/
/***  hardware dependant functions    ***/
/****************************************/


/* please note that in-memory compression doesn't work satisfactory */
int convert2JPG()
{
    struct jpeg_compress_struct cinfo;
    struct jpeg_error_mgr jerr;
    int row_stride;             /* physical row width in buffer */
    JSAMPROW row_pointer[1];    /* pointer to a single row */

    /* Initialize compression frame */
    cinfo.err = jpeg_std_error(&jerr);
    jpeg_create_compress(&cinfo);
    jpeg_mem_dest(&cinfo, &jpegImage.buf, &jpegImage.size);

    cinfo.image_width = myFrame->xRes;
    cinfo.image_height = myFrame->yRes;
    cinfo.input_components = sizeof(RGB);
    cinfo.in_color_space = JCS_RGB;

    /* call some jpeg helpers */
    jpeg_set_defaults(&cinfo);
    jpeg_set_quality(&cinfo, 100, 1);   /*set the quality [0..100]  */
    jpeg_start_compress(&cinfo, 1);

    row_stride = cinfo.image_width;

    /* Convert line by line */
    while (cinfo.next_scanline < cinfo.image_height) {
        row_pointer[0] = (JSAMPROW) (image.buf + (cinfo.next_scanline * row_stride));
        jpeg_write_scanlines(&cinfo, row_pointer, 1);
    }

    /* Finish compression and free internal memory */
    jpeg_finish_compress(&cinfo);
    jpeg_destroy_compress(&cinfo);

    return 0;
}


// Find specific Samsung device
static void drv_SamsungSPF_find()
{
    info("%s: Searching SPF.", Name);
    myDev = NULL;

    /* open USB device */
    struct usb_bus *bus;
    struct usb_device *dev;

    usb_init();
    usb_find_busses();
    usb_find_devices();

    for (bus = usb_busses; bus; bus = bus->next) {
        for (dev = bus->devices; dev; dev = dev->next) {
            if (dev->descriptor.idVendor == myFrame->vendorID) {
                if (dev->descriptor.idProduct == myFrame->productID.storageMode) {

                    info("Samsung photoframe in Mass Storage mode found.");
                    myDev = dev;

                    return;
                } else if (dev->descriptor.idProduct == myFrame->productID.monitorMode) {

                    info("Samsung photoframe in Custom Product mode found.");
                    myDev = dev;

                    return;
                }
            }
        }
    }

    myDev = 0;
}


static int drv_SamsungSPF_open()
{
    if (!myDev) {
        error("%s: No device specified!", Name);
        return -1;
    }

    int res = -1;
    char buf[256];

    if (myDev->descriptor.idProduct == myFrame->productID.storageMode) {
        info("%s: Opening device and switching to monitor mode", Name);

        myDevHandle = usb_open(myDev);
        if (!myDevHandle) {
            error("%s: Could not open device in storage mode!", Name);
            return -1;
        }

        setuid(getuid());

        strcpy(buf, "** no string **");
        res = usb_get_string_simple(myDevHandle, myDev->descriptor.iManufacturer, buf, sizeof(buf));
        debug("usb_get_string_simple => %d, %s", res, buf);

        memset(buf, 0, 256);

        res = usb_control_msg(myDevHandle, USB_TYPE_STANDARD | USB_ENDPOINT_IN,
                              USB_REQ_GET_DESCRIPTOR, 0xfe, 0xfe, buf, 0xfe, 1000);
        usb_close(myDevHandle);
        myDevHandle = NULL;

        /* the frame re-enumerates after switching, give it some time */
        int i;
        for (i = 0; i < 10; i++) {
            sleep(1);
            drv_SamsungSPF_find();
            if (myDev && myDev->descriptor.idProduct == myFrame->productID.monitorMode)
                break;
        }

        if (!myDev) {
            error("%s: Device disappeared while switching to monitor mode!", Name);
            return -1;
        }
    } else
        info("%s: No device in storage mode found", Name);

    if (myDev->descriptor.idProduct == myFrame->productID.storageMode) {
        error("%s: Was not able to switch to monitor mode!", Name);
        return -1;
    }

    if (myDev->descriptor.idProduct == myFrame->productID.monitorMode) {
        info("%s: Device '%s' is now in monitor mode.", Name, myFrame->type);

        myDevHandle = usb_open(myDev);

        if (!myDevHandle) {
            error("%s: usb_open() failed!", Name);
            return -1;
        }

        res = usb_set_configuration(myDevHandle, 1);
        if (res < 0) {
            error("%s: usb_set_configuration(1) failed: %d", Name, res);
        }

        res = usb_claim_interface(myDevHandle, 0);

        if (res < 0) {
            error("%s: usb_claim_interface(0) failed: %d", Name, res);
            usb_close(myDevHandle);
            myDevHandle = NULL;
            return -1;
        }

        info("%s: USB interface 0 claimed successfully.", Name);

        /* Vendor request 0x04: other SPF drivers need it to keep the frame in
           Mini Monitor mode. Not fatal, the answer is logged. */
        {
            char lock[1] = {0};
            res = usb_control_msg(
                myDevHandle,
                USB_TYPE_VENDOR | USB_ENDPOINT_IN,
                0x04, 0x0000, 0x0000,
                lock, sizeof(lock), 1000
            );
            if (res < 0)
                error("%s: Mini Monitor lock (0x04) failed: %d", Name, res);
            else
                info("%s: Mini Monitor lock (0x04) sent, %d byte(s), response: %02x",
                     Name, res, (unsigned char)lock[0]);
        }

        /* Vendor request 0x01: answers with bytes 2 and 3 of the image header */
        {
            char response[2] = {0};
            res = usb_control_msg(
                myDevHandle,
                USB_TYPE_VENDOR | USB_ENDPOINT_IN,
                0x01, 0x0000, 0x0000,
                response, sizeof(response), 1000
            );

            if (res != 2) {
                error("%s: Mini Monitor initialization failed: %d", Name, res);
                usb_release_interface(myDevHandle, 0);
                usb_close(myDevHandle);
                myDevHandle = NULL;
                return -1;
            }

            info("%s: Mini Monitor initialized, response: %02x %02x",
                 Name, (unsigned char)response[0],
                 (unsigned char)response[1]);
        }

        connectedAt = now_ms();
        framesSent = 0;
        usbErrors = 0;
        busyPolls = 0;

        return 0;
    }

    error("Unknown error: usb_control_msg() = %d", res);
    return -1;
}



/* Log how long the connection lasted; regular times point to a timeout in the
   frame, random ones to cable, power supply or electronics */
static void drv_SamsungSPF_lost(const char *where, const int res)
{
    if (connectedAt) {
        long t = now_ms();
        error("%s: LINK LOST in %s (%d) after %.1f s, %lu images sent, last one %.1f s ago",
              Name, where, res, (t - connectedAt) / 1000.0, framesSent,
              framesSent ? (t - lastSent) / 1000.0 : 0.0);
        connectedAt = 0;
    }
}


/* Reconnect after USB device re-enumeration */
static int drv_SamsungSPF_reconnect(void)
{
    info("%s: Attempting USB reconnection...", Name);

    if (myDevHandle) {
        usb_close(myDevHandle);
        myDevHandle = NULL;
    }

    myDev = NULL;
    drv_SamsungSPF_find();

    if (!myDev) {
        error("%s: Samsung device not found during reconnection.", Name);
        return -1;
    }

    if (drv_SamsungSPF_open() != 0) {
        error("%s: USB reconnection failed.", Name);
        return -1;
    }

    info("%s: USB reconnection successful.", Name);
    image.dirty = 1;
    return 0;
}


/* Handle a failed transfer: -19 means the device is gone, anything else gets
   MAX_USB_ERRORS attempts before the device is reset.
   Afterwards myDevHandle is NULL if the connection has to be set up again. */
static void drv_SamsungSPF_failed(const char *where, const int res)
{
    error("%s: %s failed: %d", Name, where, res);

    if (res != -19 && ++usbErrors < MAX_USB_ERRORS)
        return;

    drv_SamsungSPF_lost(where, res);

    if (myDevHandle) {
        if (res != -19) {
            info("%s: Resetting USB device", Name);
            usb_reset(myDevHandle);
        }
        usb_close(myDevHandle);
        myDevHandle = NULL;
    }
    usbErrors = 0;
}


/* dummy function that sends something to the display */
static int drv_SamsungSPF_send(char *data, unsigned int len)
{
    const unsigned int block_size = 65536;
    const unsigned int transfer_size = 16384;
    const unsigned int header_size = 12;
    const unsigned int trailer_size = 2;
    const int usb_timeout = 5000;
    const int usb_endpoint = 0x02;

    unsigned int raw_size;
    unsigned int total_size;
    unsigned int offset;
    unsigned int payload_size;
    unsigned char *packet;
    int ret;

    if (len > 0xffffffffU - header_size - trailer_size) {
        error("%s: JPEG image too large.", Name);
        return -1;
    }

    raw_size = header_size + len + trailer_size;
    total_size = ((raw_size + block_size - 1) / block_size) * block_size;
    payload_size = len + header_size + trailer_size;

    packet = calloc(total_size, 1);
    if (!packet) {
        error("%s: Unable to allocate USB packet.", Name);
        return -1;
    }

    packet[0] = 0xa5;
    packet[1] = 0x5a;
    packet[2] = 0x18;
    packet[3] = 0x04;

    /* Enigma2: JPEG length + 14, little endian */
    packet[4] = (unsigned char)((payload_size >> 0) & 0xff);
    packet[5] = (unsigned char)((payload_size >> 8) & 0xff);
    packet[6] = (unsigned char)((payload_size >> 16) & 0xff);
    packet[7] = (unsigned char)((payload_size >> 24) & 0xff);

    packet[8] = 0x48;
    packet[9] = 0x00;
    packet[10] = 0x00;
    packet[11] = 0x00;

    memcpy(packet + header_size, data, len);

    packet[header_size + len] = 0xff;
    packet[header_size + len + 1] = 0x00;

    debug("SPF JPEG: %u bytes, USB packet: %u bytes",
          len, total_size);

    for (offset = 0; offset < total_size; offset += transfer_size) {
    ret = usb_bulk_write(
        myDevHandle,
        usb_endpoint,
        (char *)packet + offset,
        transfer_size,
        usb_timeout
    );

        if (ret != (int)transfer_size) {
            error("%s: USB transfer failed: %d of %u bytes",
                  Name, ret, transfer_size);
            free(packet);
            drv_SamsungSPF_failed("image transfer", ret);
            return -1;
        }
    }

    free(packet);
    return 0;
}


/* for graphic displays only */
static void drv_SamsungSPF_blit(const int row, const int col, const int height, const int width)
{
    int r, c;

    for (r = row; r < row + height; r++) {
        for (c = col; c < col + width; c++) {
            RGB p1 = image.buf[r * myFrame->xRes + c];
            RGBA p2 = drv_generic_graphic_rgb(r, c);
            if (p1.R != p2.R || p1.G != p2.G || p1.B != p2.B) {
                image.buf[r * myFrame->xRes + c].R = p2.R;
                image.buf[r * myFrame->xRes + c].G = p2.G;
                image.buf[r * myFrame->xRes + c].B = p2.B;
                image.dirty = 1;
            }
        }
    }
}


static void drv_SamsungSPF_timer( __attribute__ ((unused))
                                 void *notused)
{
    /* Recover USB connection first */
    if (!myDevHandle) {
        if (drv_SamsungSPF_reconnect() != 0)
            return;
    }

    if (statusPoll) {
        unsigned char status[2] = {0};

        int res = usb_control_msg(
            myDevHandle,
            USB_TYPE_VENDOR | USB_ENDPOINT_IN,
            0x06, 0x0000, 0x0000,
            (char *)status, sizeof(status), 1000
        );

        if (res != 2) {
            drv_SamsungSPF_failed("status poll", res);
            return;
        }

        if (status[0] != 0 && ++busyPolls < MAX_BUSY_POLLS) {
            debug("%s: Mini Monitor busy: %02x %02x",
                  Name, status[0], status[1]);
            return;
        }
        if (status[0] != 0)
            info("%s: Mini Monitor still busy (%02x %02x), sending anyway",
                 Name, status[0], status[1]);
        busyPolls = 0;
    }

    /* send if the image has changed or the last one is too old */
    if (!image.dirty && (resendInterval <= 0 || now_ms() - lastSent < resendInterval))
        return;

    debug("writing jpeg (%s)...", image.dirty ? "FB dirty" : "resend");

    convert2JPG();

    if (drv_SamsungSPF_send((char *) jpegImage.buf, jpegImage.size) != 0) {
        error("%s: Error occurred while sending jpeg image to device.", Name);
        image.dirty = 1;
    } else {
        /* Keep Mini Monitor active after successful JPEG transfer */
        char response[2] = {0};
        int res;

        lastSent = now_ms();
        framesSent++;
        image.dirty = 0;

        res = usb_control_msg(
            myDevHandle,
            USB_TYPE_VENDOR | USB_ENDPOINT_IN,
            0x01, 0x0000, 0x0000,
            response, sizeof(response), 1000
        );

        if (res != 2)
            drv_SamsungSPF_failed("keepalive", res);
        else
            usbErrors = 0;
    }

    /* Release JPEG buffer after each attempt */
    if (jpegImage.buf) {
        free(jpegImage.buf);
        jpegImage.buf = NULL;
    }
    jpegImage.size = 0;
}


/* start graphic display */
static int drv_SamsungSPF_start(const char *section)
{
    int timerInterval = 1000;
    char *s;

    cfg_number(section, "update", timerInterval, 0, -1, &timerInterval);
    debug("Updating display every %dms", timerInterval);

    cfg_number(section, "Resend", resendInterval, 0, -1, &resendInterval);
    cfg_number(section, "StatusPoll", statusPoll, 0, 1, &statusPoll);
    info("%s: Resend every %d ms, status poll %s", Name, resendInterval, statusPoll ? "on" : "off");

    DROWS = myFrame->yRes;
    DCOLS = myFrame->xRes;
    info("%s: Using SPF with %dx%d pixels.", Name, DCOLS, DROWS);

    s = cfg_get(section, "Font", "6x8");
    if (s == NULL || *s == '\0') {
        error("%s: no '%s.Font' entry from %s", Name, section, cfg_source());
        return -1;
    }

    XRES = -1;
    YRES = -1;
    if (sscanf(s, "%dx%d", &XRES, &YRES) != 2 || XRES < 1 || YRES < 1) {
        error("%s: bad Font '%s' from %s", Name, s, cfg_source());
        return -1;
    }

    if (XRES < 6 || YRES < 8) {
        error("%s: bad Font '%s' from %s (must be at least 6x8)", Name, s, cfg_source());
        return -1;
    }
    free(s);

    /* Allocate framebuffer */
    image.fbsize = myFrame->xRes * myFrame->yRes * sizeof(RGB);
    image.buf = malloc(image.fbsize);
    if (image.buf == NULL) {
        error("%s: Not enough free memory for framebuffer.", Name);
        return -1;
    }
    memset(image.buf, 128, image.fbsize);
    image.dirty = 0;

    /* JPEG buffer is allocated by jpeglib */
    jpegImage.buf = 0;
    jpegImage.size = 0;

    /* send a first image right away: until the layout is ready the timer does
       not run, and the frame may not wait that long */
    image.dirty = 1;
    drv_SamsungSPF_timer(NULL);

    /* regularly transmit the image */
    timer_add(drv_SamsungSPF_timer, NULL, timerInterval, 0);

    return 0;
}



/****************************************/
/***        exported functions        ***/
/****************************************/


/* list models */
int drv_SamsungSPF_list(void)
{
    int i;

    printf("SamsungSPF driver, supported models [");
    for (i = 0; i < numFrames; i++) {
        printf("%s", spfDevices[i].type);
        if (i < numFrames - 1)
            printf(", ");
    }
    printf("]\n");

    return 0;
}


/* initialize driver & display */
/* use this function for a graphic display */
int drv_SamsungSPF_init(const char *section, const int quiet)
{
    info("%s: Initializing SPF.", Name);

    char *s;
    int i;

    myDev = 0;
    myFrame = 0;

    // Look for model entry in config
    s = cfg_get(section, "Model", NULL);
    if (s == NULL || *s != '\0') {
        s = cfg_get(section, "Model", NULL);
        if (s == NULL || *s == '\0') {

            drv_SamsungSPF_list();
            error("%s: no '%s.Model' entry from %s", Name, section, cfg_source());
            return -1;
        }
    }
    // Look for specified device
    for (i = 0; i < numFrames; i++) {
        if (strcasecmp(s, spfDevices[i].type) == 0) {
            myFrame = &spfDevices[i];
            info("%s: Configured for model %s.", Name, spfDevices[i].type);
            break;
        }
    }

    if (!myFrame) {
        drv_SamsungSPF_list();
        error("%s: unknown model '%s'!", Name, s);
        return -1;
    }

    free(s);

    /* try to open USB device */
    drv_SamsungSPF_find();
    if (!myDev) {
        error("%s: No Samsung '%s' found!", Name, myFrame->type);
        return -1;
    }

    /* open display and switch to monitor mode if necessary */
    if (drv_SamsungSPF_open() == -1)
        return -1;

    int ret;

    /* real worker functions */
    drv_generic_graphic_real_blit = drv_SamsungSPF_blit;

    /* start display */
    if ((ret = drv_SamsungSPF_start(section)) != 0)
        return ret;

    /* initialize generic graphic driver */
    if ((ret = drv_generic_graphic_init(section, Name)) != 0)
        return ret;

    if (!quiet) {
        char buffer[40];
        qprintf(buffer, sizeof(buffer), "%s %dx%d", Name, DCOLS, DROWS);
        if (drv_generic_graphic_greet(buffer, NULL)) {
            sleep(3);
            drv_generic_graphic_clear();
        }
    }

    return 0;
}


/* close driver & display */
/* use this function for a graphic display */
int drv_SamsungSPF_quit(const int quiet)
{

    info("%s: shutting down.", Name);

    /* clear display */
    drv_generic_graphic_clear();

    /* say goodbye... */
    if (!quiet) {
        drv_generic_graphic_greet("goodbye!", NULL);
    }

    drv_generic_graphic_quit();

    debug("closing connection");
    printf("%s: Closing driver...\n", Name);
    if (myDevHandle) {
        usb_close(myDevHandle);
        myDevHandle = NULL;
    }

    return (0);
}


/* use this one for a graphic display */
DRIVER drv_SamsungSPF = {
    .name = Name,
    .list = drv_SamsungSPF_list,
    .init = drv_SamsungSPF_init,
    .quit = drv_SamsungSPF_quit,
};
