; Demonstracao do processador no Simple Simulator de terminal.
; Imprime CPU OK se memoria, ULA, desvios e pilha funcionarem.
    jmp inicio

mensagem: string "CPU OK"
falha: string "FALHA"
dado: var #1

inicio:
    loadn r0, #20
    store dado, r0
    load r1, dado
    loadn r2, #dado
    loadn r3, #22
    storei r2, r3
    loadi r3, r2
    add r4, r1, r3
    loadn r5, #42
    cmp r4, r5
    jne erro
    push r4
    loadn r4, #0
    call restaura
    pop r4
    cmp r4, r5
    jne erro
    loadn r6, #mensagem
    jmp escreve

restaura:
    ; A subrotina tem seu proprio uso de pilha, acima do endereco de retorno.
    push r5
    pop r5
    rts

erro:
    loadn r6, #falha
escreve:
    loadn r7, #0
proximo:
    loadi r0, r6
    cmp r0, r7
    jeq fim
    outchar r0, r7
    inc r6
    jmp proximo
fim:
    halt
