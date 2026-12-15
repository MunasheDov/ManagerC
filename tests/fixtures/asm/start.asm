section .text
global start
start:
    call clear
    ret

clear:
    xor eax, eax
    ret
