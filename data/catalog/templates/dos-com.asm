; A .COM program: DOS loads it at offset 100h of its segment.
        org     100h

        mov     dx, message
        mov     ah, 09h         ; DOS: write the string up to '$'
        int     21h
        mov     ax, 4C00h       ; DOS: end the program, exit code 0
        int     21h

message db      "Hello, world!", 13, 10, "$"
