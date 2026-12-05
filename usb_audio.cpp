// USB Audio Class 1 speaker for radio audio, with an asynchronous
// feedback endpoint. See usb_audio.h.

#include "usb_audio.h"

#ifdef HAS_USB_AUDIO

#include <math.h>
#include <Adafruit_TinyUSB.h>
#include "device/usbd_pvt.h"

#define SAMPLE_RATE       48000
#define CHANNELS          2
#define BYTES_PER_FRAME   (CHANNELS * 2)
// One more frame than 1 ms of audio, since the host sends 49 when the
// feedback asks for a little more than 48
#define EP_SIZE           ((SAMPLE_RATE / 1000 + 1) * BYTES_PER_FRAME)

// Feedback, in samples per 1 ms frame as a 10.14 fixed-point number in 3
// bytes: the full-speed format of USB Audio 1.0. The host reads it every
// 2^FB_REFRESH ms.
#define FB_SIZE           3
#define FB_REFRESH        3
#define FB_NOMINAL        ((uint32_t)(SAMPLE_RATE / 1000) << 14)
// Feedback change per frame of distance from the buffer's set point. At
// this gain the buffer settles about 0.5 s after a change, a 100 ppm clock
// difference holds it about 2.5 frames off its set point, and USB packet
// jitter (a frame or two) barely moves the rate.
#define FB_GAIN           32
// Never ask for more than 1% off the nominal rate
#define FB_LIMIT          (FB_NOMINAL / 100)

// Entity IDs in the audio function
#define ID_INPUT_TERMINAL   1
#define ID_FEATURE_UNIT     2
#define ID_OUTPUT_TERMINAL  3

// USB Audio 1.0 requests and control selectors
#define UAC1_SET_CUR        0x01
#define UAC1_GET_CUR        0x81
#define UAC1_GET_MIN        0x82
#define UAC1_GET_MAX        0x83
#define UAC1_GET_RES        0x84
#define UAC1_FU_MUTE        0x01
#define UAC1_FU_VOLUME      0x02
#define UAC1_EP_SAMPLING_FREQ 0x01

// Host volume range, in 1/256 dB
#define VOLUME_MIN          (-60 * 256)
#define VOLUME_MAX          0
#define VOLUME_RES          256

// ---- Ring buffer between the USB task (core 0) and the DAC (core 1) ------
// Only core 0 writes ringHead and only core 1 writes ringTail.

#define RING_FRAMES   2048u                 // power of two
#define RING_MASK     (RING_FRAMES - 1)
#define TARGET_FILL   512u                  // ~10.7 ms
// With the feedback working the level stays within a few frames of its
// set point. Outside this window, as with a host that ignores the
// feedback, a frame is dropped or repeated to bring it back.
#define FILL_WINDOW   256u

static uint32_t ring[RING_FRAMES];
static volatile uint32_t ringHead = 0;
static volatile uint32_t ringTail = 0;

static volatile bool streaming = false;     // host has selected alt setting 1
static volatile int32_t gainQ15 = 32768;    // host volume and mute, 1.0 = 32768
static volatile int32_t volumeQ15 = 32768;  // host volume without its mute
// Smoothed buffer level in frames, Q8, from core 1, for the feedback;
// negative while playback hasn't started
static volatile int32_t avgFillQ8 = -1;

// ---- Interface and endpoint state ------------------------------------------

static uint8_t itfControl = 0xFF;
static uint8_t itfStreaming = 0xFF;
static uint8_t epOut = 0;
static uint8_t epFb = 0;
static uint8_t altSetting = 0;
static const tusb_desc_endpoint_t *epOutDesc = nullptr;
static const tusb_desc_endpoint_t *epFbDesc = nullptr;

static int16_t volume = 0;                  // 1/256 dB
static uint8_t mute = 0;

CFG_TUSB_MEM_ALIGN static uint8_t epBuf[EP_SIZE];
CFG_TUSB_MEM_ALIGN static uint8_t fbBuf[4];
CFG_TUSB_MEM_ALIGN static uint8_t ctrlBuf[4];

static void updateGain() {
  volumeQ15 = (int32_t)lrintf(32768.0f * powf(10.0f, (volume / 256.0f) / 20.0f));
  gainQ15 = mute ? 0 : volumeQ15;
}

int32_t usbAudioVolumeQ15() {
  return volumeQ15;
}

// The rate to ask the host for: nominal, nudged by how far the buffer is
// from its set point
static uint32_t feedbackValue() {
  int32_t avg = avgFillQ8;
  if (avg < 0) return FB_NOMINAL;
  int32_t err = (int32_t)TARGET_FILL - (avg >> 8);
  int32_t adj = err * FB_GAIN;
  if (adj > (int32_t)FB_LIMIT) adj = FB_LIMIT;
  if (adj < -(int32_t)FB_LIMIT) adj = -(int32_t)FB_LIMIT;
  return (uint32_t)((int32_t)FB_NOMINAL + adj);
}

static void sendFeedback(uint8_t rhport) {
  uint32_t fb = feedbackValue();
  fbBuf[0] = (uint8_t)fb;
  fbBuf[1] = (uint8_t)(fb >> 8);
  fbBuf[2] = (uint8_t)(fb >> 16);
  usbd_edpt_xfer(rhport, epFb, fbBuf, FB_SIZE, false);
}

// ---- Descriptors -------------------------------------------------------------

#define AC_CS_TOTAL_LEN (9 + 12 + 10 + 9)
#define FUNCTION_LEN    (8 + 9 + AC_CS_TOTAL_LEN + 9 + 9 + 7 + 11 + 9 + 7 + 9)

class UsbAudioInterface : public Adafruit_USBD_Interface {
public:
  uint16_t getInterfaceDescriptor(uint8_t itfnum_deprecated, uint8_t *buf, uint16_t bufsize) override {
    (void)itfnum_deprecated;
    if (!buf) return FUNCTION_LEN;
    if (bufsize < FUNCTION_LEN) return 0;

    uint8_t itf = TinyUSBDevice.allocInterface(2);
    uint8_t ep = TinyUSBDevice.allocEndpoint(TUSB_DIR_OUT);
    uint8_t fb = TinyUSBDevice.allocEndpoint(TUSB_DIR_IN);

    const uint8_t desc[] = {
      // Interface Association: AudioControl + AudioStreaming
      8, TUSB_DESC_INTERFACE_ASSOCIATION, itf, 2, TUSB_CLASS_AUDIO, 0x01, 0x00, 0,

      // Standard AudioControl interface
      9, TUSB_DESC_INTERFACE, itf, 0, 0, TUSB_CLASS_AUDIO, 0x01, 0x00, 0,
      // Class-specific AC header, ADC 1.0, one streaming interface
      9, 0x24, 0x01, 0x00, 0x01, U16_TO_U8S_LE(AC_CS_TOTAL_LEN), 1, (uint8_t)(itf + 1),
      // Input terminal: USB streaming, stereo (left front, right front)
      12, 0x24, 0x02, ID_INPUT_TERMINAL, U16_TO_U8S_LE(0x0101), 0, CHANNELS,
          U16_TO_U8S_LE(0x0003), 0, 0,
      // Feature unit: master mute and volume
      10, 0x24, 0x06, ID_FEATURE_UNIT, ID_INPUT_TERMINAL, 1, 0x03, 0x00, 0x00, 0,
      // Output terminal: headphones
      9, 0x24, 0x03, ID_OUTPUT_TERMINAL, U16_TO_U8S_LE(0x0302), 0, ID_FEATURE_UNIT, 0,

      // AudioStreaming interface, alternate 0: no bandwidth
      9, TUSB_DESC_INTERFACE, (uint8_t)(itf + 1), 0, 0, TUSB_CLASS_AUDIO, 0x02, 0x00, 0,
      // AudioStreaming interface, alternate 1: streaming, with the
      // feedback endpoint
      9, TUSB_DESC_INTERFACE, (uint8_t)(itf + 1), 1, 2, TUSB_CLASS_AUDIO, 0x02, 0x00, 0,
      // Class-specific AS general: linked to the input terminal, PCM
      7, 0x24, 0x01, ID_INPUT_TERMINAL, 1, U16_TO_U8S_LE(0x0001),
      // Type I format: stereo, 16 bits, one sample rate
      11, 0x24, 0x02, 0x01, CHANNELS, 2, 16, 1,
          (uint8_t)(SAMPLE_RATE & 0xFF), (uint8_t)((SAMPLE_RATE >> 8) & 0xFF), (uint8_t)(SAMPLE_RATE >> 16),
      // Standard isochronous OUT endpoint (Audio 1.0 form, 9 bytes):
      // asynchronous, synchronised by the feedback endpoint
      9, TUSB_DESC_ENDPOINT, ep, (uint8_t)((uint8_t)TUSB_XFER_ISOCHRONOUS | (uint8_t)TUSB_ISO_EP_ATT_ASYNCHRONOUS),
          U16_TO_U8S_LE(EP_SIZE), 1, 0, fb,
      // Class-specific endpoint: sampling frequency control
      7, 0x25, 0x01, 0x01, 0, U16_TO_U8S_LE(0),
      // Standard isochronous IN endpoint for the feedback (Audio 1.0 form)
      9, TUSB_DESC_ENDPOINT, fb, (uint8_t)TUSB_XFER_ISOCHRONOUS,
          U16_TO_U8S_LE(FB_SIZE), 1, FB_REFRESH, 0,
    };
    static_assert(sizeof(desc) == FUNCTION_LEN, "audio descriptor length");
    memcpy(buf, desc, sizeof(desc));
    return sizeof(desc);
  }
};

static UsbAudioInterface audioInterface;

void usbAudioBegin() {
  updateGain();
  TinyUSBDevice.addInterface(audioInterface);
}

// ---- Class driver --------------------------------------------------------------

static void audioInit(void) {
  itfControl = itfStreaming = 0xFF;
  epOut = epFb = 0;
  epOutDesc = epFbDesc = nullptr;
  altSetting = 0;
  streaming = false;
}

static bool audioDeinit(void) {
  return true;
}

static void audioReset(uint8_t rhport) {
  (void)rhport;
  audioInit();
}

// Claims the AudioControl interface and the AudioStreaming interface after
// it, but only when that is audio streaming: the MIDI function also starts
// with an AudioControl interface and must go to the MIDI driver.
static uint16_t audioOpen(uint8_t rhport, tusb_desc_interface_t const *desc, uint16_t maxLen) {
  if (desc->bInterfaceClass != TUSB_CLASS_AUDIO || desc->bInterfaceSubClass != 0x01) return 0;

  const uint8_t *p = (const uint8_t *)desc;
  const uint8_t *end = p + maxLen;
  const uint8_t *next = tu_desc_next(p);
  while (next < end && tu_desc_type(next) != TUSB_DESC_INTERFACE) next = tu_desc_next(next);
  if (next >= end) return 0;
  const tusb_desc_interface_t *as = (const tusb_desc_interface_t *)next;
  if (as->bInterfaceClass != TUSB_CLASS_AUDIO || as->bInterfaceSubClass != 0x02) return 0;

  itfControl = desc->bInterfaceNumber;
  itfStreaming = as->bInterfaceNumber;

  // Walk to the end of the streaming interface's alternate settings,
  // noting the endpoints
  p = next;
  while (p < end) {
    if (tu_desc_type(p) == TUSB_DESC_INTERFACE &&
        ((const tusb_desc_interface_t *)p)->bInterfaceNumber != itfStreaming) break;
    if (tu_desc_type(p) == TUSB_DESC_INTERFACE_ASSOCIATION) break;
    if (tu_desc_type(p) == TUSB_DESC_ENDPOINT) {
      const tusb_desc_endpoint_t *d = (const tusb_desc_endpoint_t *)p;
      if (tu_edpt_dir(d->bEndpointAddress) == TUSB_DIR_OUT) {
        epOutDesc = d;
        epOut = d->bEndpointAddress;
      } else {
        epFbDesc = d;
        epFb = d->bEndpointAddress;
      }
    }
    p = tu_desc_next(p);
  }
  if (!epOut || !epFb) return 0;

  usbd_edpt_iso_alloc(rhport, epOut, EP_SIZE);
  usbd_edpt_iso_alloc(rhport, epFb, FB_SIZE);
  return (uint16_t)(p - (const uint8_t *)desc);
}

static void setStreaming(uint8_t rhport, uint8_t alt) {
  altSetting = alt;
  if (alt == 1) {
    // Activating aborts anything still queued from an earlier stream
    usbd_edpt_iso_activate(rhport, epOutDesc);
    usbd_edpt_iso_activate(rhport, epFbDesc);
    usbd_edpt_xfer(rhport, epOut, epBuf, EP_SIZE, false);
    sendFeedback(rhport);
    streaming = true;
  } else {
    // The endpoints stay allocated; no new transfers are queued
    streaming = false;
  }
}

static bool audioControl(uint8_t rhport, uint8_t stage, tusb_control_request_t const *req) {
  const uint8_t type = req->bmRequestType_bit.type;
  const uint8_t recipient = req->bmRequestType_bit.recipient;

  if (type == TUSB_REQ_TYPE_STANDARD && recipient == TUSB_REQ_RCPT_INTERFACE) {
    const uint8_t itf = tu_u16_low(req->wIndex);
    if (req->bRequest == TUSB_REQ_SET_INTERFACE) {
      if (stage != CONTROL_STAGE_SETUP) return true;
      if (itf == itfStreaming) {
        uint8_t alt = tu_u16_low(req->wValue);
        if (alt > 1) return false;
        setStreaming(rhport, alt);
      } else if (tu_u16_low(req->wValue) != 0) {
        return false;                       // AudioControl has only alternate 0
      }
      return tud_control_status(rhport, req);
    }
    if (req->bRequest == TUSB_REQ_GET_INTERFACE) {
      if (stage != CONTROL_STAGE_SETUP) return true;
      ctrlBuf[0] = (itf == itfStreaming) ? altSetting : 0;
      return tud_control_xfer(rhport, req, ctrlBuf, 1);
    }
    return false;
  }

  if (type != TUSB_REQ_TYPE_CLASS) return false;

  if (recipient == TUSB_REQ_RCPT_INTERFACE) {
    if (tu_u16_high(req->wIndex) != ID_FEATURE_UNIT) return false;
    const uint8_t cs = tu_u16_high(req->wValue);
    if (tu_u16_low(req->wValue) != 0) return false;  // master channel only

    if (req->bRequest == UAC1_SET_CUR) {
      if (stage == CONTROL_STAGE_SETUP) {
        if (req->wLength > sizeof(ctrlBuf)) return false;
        return tud_control_xfer(rhport, req, ctrlBuf, req->wLength);
      }
      if (stage == CONTROL_STAGE_DATA) {
        if (cs == UAC1_FU_MUTE) {
          mute = ctrlBuf[0];
        } else if (cs == UAC1_FU_VOLUME) {
          int16_t v = (int16_t)tu_u16(ctrlBuf[1], ctrlBuf[0]);
          if (v < VOLUME_MIN) v = VOLUME_MIN;
          if (v > VOLUME_MAX) v = VOLUME_MAX;
          volume = v;
        }
        updateGain();
      }
      return true;
    }

    if (stage != CONTROL_STAGE_SETUP) return true;
    if (cs == UAC1_FU_MUTE && req->bRequest == UAC1_GET_CUR) {
      ctrlBuf[0] = mute;
      return tud_control_xfer(rhport, req, ctrlBuf, 1);
    }
    if (cs == UAC1_FU_VOLUME) {
      int16_t v;
      switch (req->bRequest) {
        case UAC1_GET_CUR: v = volume; break;
        case UAC1_GET_MIN: v = VOLUME_MIN; break;
        case UAC1_GET_MAX: v = VOLUME_MAX; break;
        case UAC1_GET_RES: v = VOLUME_RES; break;
        default: return false;
      }
      ctrlBuf[0] = tu_u16_low((uint16_t)v);
      ctrlBuf[1] = tu_u16_high((uint16_t)v);
      return tud_control_xfer(rhport, req, ctrlBuf, 2);
    }
    return false;
  }

  if (recipient == TUSB_REQ_RCPT_ENDPOINT) {
    if (tu_u16_high(req->wValue) != UAC1_EP_SAMPLING_FREQ) return false;
    if (req->bRequest == UAC1_SET_CUR) {
      // Only 48 kHz is offered, so accept and ignore the value
      if (stage == CONTROL_STAGE_SETUP) {
        if (req->wLength > sizeof(ctrlBuf)) return false;
        return tud_control_xfer(rhport, req, ctrlBuf, req->wLength);
      }
      return true;
    }
    if (req->bRequest == UAC1_GET_CUR) {
      if (stage != CONTROL_STAGE_SETUP) return true;
      ctrlBuf[0] = (uint8_t)(SAMPLE_RATE & 0xFF);
      ctrlBuf[1] = (uint8_t)((SAMPLE_RATE >> 8) & 0xFF);
      ctrlBuf[2] = (uint8_t)(SAMPLE_RATE >> 16);
      return tud_control_xfer(rhport, req, ctrlBuf, 3);
    }
    return false;
  }
  return false;
}

static bool audioXfer(uint8_t rhport, uint8_t ep, xfer_result_t result, uint32_t bytes) {
  if (ep == epFb) {
    if (altSetting == 1) sendFeedback(rhport);
    return true;
  }
  if (ep != epOut) return false;

  if (result == XFER_RESULT_SUCCESS) {
    uint32_t frames = bytes / BYTES_PER_FRAME;
    uint32_t head = ringHead;
    uint32_t space = RING_FRAMES - (head - ringTail);
    if (frames > space) frames = space;     // overflow: drop the excess
    for (uint32_t i = 0; i < frames; i++) {
      uint32_t f;
      memcpy(&f, &epBuf[i * BYTES_PER_FRAME], sizeof(f));
      ring[head & RING_MASK] = f;
      head++;
    }
    __sync_synchronize();                   // data before the new head
    ringHead = head;
  }

  if (altSetting == 1) usbd_edpt_xfer(rhport, epOut, epBuf, EP_SIZE, false);
  return true;
}

static const usbd_class_driver_t audioDriver = {
  .name = "UAC1",
  .init = audioInit,
  .deinit = audioDeinit,
  .reset = audioReset,
  .open = audioOpen,
  .control_xfer_cb = audioControl,
  .xfer_cb = audioXfer,
  .xfer_isr = NULL,
  .sof = NULL,
};

extern "C" usbd_class_driver_t const *usbd_app_driver_get_cb(uint8_t *driver_count) {
  *driver_count = 1;
  return &audioDriver;
}

// ---- Playback on core 1 ------------------------------------------------------

void usbAudioNextFrame(int16_t &left, int16_t &right) {
  static bool primed = false;
  static uint32_t sinceCorrection = 0;
  static int32_t avgFill = 0;               // smoothed fill level, Q8

  left = right = 0;
  uint32_t tail = ringTail;
  int32_t fill = (int32_t)(ringHead - tail);

  if (!primed) {
    // Wait until the buffer reaches its set point
    if (!streaming || fill < (int32_t)TARGET_FILL) return;
    primed = true;
    sinceCorrection = 0;
    avgFill = fill << 8;
  }
  if (fill <= 0) {
    primed = false;                         // underrun or the stream stopped
    avgFillQ8 = -1;
    return;
  }
  __sync_synchronize();                     // new head before its data

  // Smooth over ~20 ms so USB packet jitter doesn't move the feedback
  avgFill += ((fill << 8) - avgFill) >> 10;
  avgFillQ8 = avgFill;

  uint32_t f = ring[tail & RING_MASK];
  uint32_t advance = 1;
  // Once a millisecond, if the level has strayed outside the window,
  // nudge it back by skipping or repeating one frame. With the feedback
  // working this never happens.
  if (++sinceCorrection >= SAMPLE_RATE / 1000) {
    sinceCorrection = 0;
    int32_t level = avgFill >> 8;
    if (level > (int32_t)(TARGET_FILL + FILL_WINDOW)) advance = 2;
    else if (level < (int32_t)(TARGET_FILL - FILL_WINDOW)) advance = 0;
  }
  if (advance > (uint32_t)fill) advance = (uint32_t)fill;
  ringTail = tail + advance;

  int32_t g = gainQ15;
  left = (int16_t)(((int32_t)(int16_t)(f & 0xFFFF) * g) >> 15);
  right = (int16_t)(((int32_t)(int16_t)(f >> 16) * g) >> 15);
}

#endif
