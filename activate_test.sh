curl https://qc.corewing.com/api/activations/temp-delete/by-device/80-B5-4E-D7-48-EC
sleep 1
idf.py -p /dev/ttyACM0 erase-flash 
sleep 1
idf.py -p /dev/ttyACM0 build flash monitor
