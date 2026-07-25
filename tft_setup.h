#ifndef USER_SETUP_LOADED
#define USER_SETUP_LOADED
#endif

#define USER_SETUP_ID 501
#define GC9A01_DRIVER

#define TFT_RGB_ORDER TFT_RGB
#define TFT_WIDTH 240
#define TFT_HEIGHT 240

#define TFT_MISO D9
#define TFT_MOSI D10
#define TFT_SCLK D8
#define TFT_CS   D1
#define TFT_DC   D3
#define TFT_RST  -1
#define TFT_BL   D6
#define TFT_BACKLIGHT_ON HIGH

#define CHSC6X_DRIVER
#define TOUCH_INT D7
#define TOUCH_WIRE Wire

#define LOAD_GLCD
#define LOAD_FONT2
#define LOAD_FONT4
#define LOAD_FONT6
#define LOAD_FONT7
#define LOAD_FONT8
#define LOAD_GFXFF
#define SMOOTH_FONT
