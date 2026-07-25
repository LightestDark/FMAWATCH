# FMAWATCH
Code for the FMA Watch Project 

Three points to keep in mind

1. Double check your Ip address for the ESP32 S3 SENSE is the same, I am 99% percent sure they all share the same IP, but if not, finD and just quickly change the one line in the code to fit your needs
2. To set your battery max and minimum - set #define CALIBRATE_BATTERY false to true, then charge your battery to full, record the mv on the round screen and then set a minimum you would feel safe using ( i did 500mv below my max)
3. You will need to install a few libraries AND MAKE SURE ALL THE .h FILES ARE IN THE SAME FOLDER AS THE .ino FILE
- refer to https://wiki.seeedstudio.com/get_start_round_display/ for Seeed_Arduino_RoundDisplay and Seeed_GFX
 T_eSPI
Author: Bodmer
ESP32 by Espressif Systems
I recommend using a recent stable version (3.x works well for the XIAO ESP32S3).
