#!/bin/bash

# purpose: modify the magic of the elf file to make it invalid

prereq=$1
target=$2

cp $prereq $target

# the first 4 bytes are the magic: 0x7f 'E' 'L' 'F'
# change the byte at position 1 to 'D'
printf "D" | dd of=$target bs=1 count=1 seek=1 conv=notrunc