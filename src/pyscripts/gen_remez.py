#!/usr/bin/env python3
import scipy

numtaps = 71 # should be 4m+3 (3, 7, 11, 15, 19, ...)
bands = [0, 0.20833333333, 0.29166666666, 0.5]
desired = [1.0, 0.0]
h = scipy.signal.remez(numtaps, bands, desired)

print('#define C00 % .19ff' % h[(numtaps-1)//2])
for i in range(1+(numtaps//4)):
    print('#define C%02d % .19ff' % (1+(i*2), h[((numtaps-1)//2)+1+(i*2)]))
