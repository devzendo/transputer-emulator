#!/bin/bash
export PATH=$PATH:/opt/parachute/bin
tmasm -c -b hello.bin -l hello.lst hello.asm
tmasm-lst-to-sym.pl hello.lst

