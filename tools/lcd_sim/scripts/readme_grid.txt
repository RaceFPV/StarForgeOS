# README screenshot: the 8-pilot grid, a full heat (P7 on the HD band)
# Run: tools/lcd_sim/build/lcdsim tools/lcd_sim/scripts/readme_grid.txt
pilots 8
mhz 0 5658
mhz 1 5695
mhz 2 5732
mhz 3 5769
mhz 4 5806
mhz 5 5843
mhz 6 5660
mhz 7 5917
rssi 0 142
rssi 1 96
rssi 2 118
rssi 3 131
rssi 4 74
rssi 5 127
rssi 6 108
rssi 7 88
laps 0 6 12280 12110
laps 1 5 12410 12240
laps 2 5 12520 12280
laps 3 4 12610 12350
laps 4 4 12700 12410
laps 5 3 12880 12460
laps 6 2 12950 12520
laps 7 1 13110 12630
sel 0
wait 400
swipe 160 160 60 160 5 30      # timer -> grid
wait 500
shot readme_grid
