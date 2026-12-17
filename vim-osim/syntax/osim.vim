if exists("b:current_syntax")
    finish
endif

" Komentarze (# do końca linii)
syn keyword osimTodo contained TODO FIXME NOTE XXX
syn match osimComment "#.*$" contains=osimTodo

" Słowa kluczowe sterujące i strukturalne
syn keyword osimKeyword symbol struct ro return if elif else while for foreach switch enum map asm include break continue

" Wbudowane symbole specjalne i wartości logiczne
syn keyword osimBuiltin got it
syn match osimBuiltin "\v<(alloc\$|free\$)>"
syn keyword osimBoolean true false

" Typy danych (z obsługą modyfikatora unsigned '+', np. byte+, int+)
syn keyword osimType void byte short int long ultra float double char bool bits ptr string enum
syn match osimType "\v<(byte|short|int|long|ultra)\+"
syn match osimType "\v<(ptr|string)\$>"

" Literały: string, char, strumień bitów (`10110`)
syn region osimString start=+"+ skip=+\\\\\|\\"+ end=+"+
syn match osimChar "\v'([^'\\]|\\.)'"
syn match osimBits "\v`[01]+`"

" Liczby: szesnastkowe, zmiennoprzecinkowe i całkowite
syn match osimNumber "\v<0[xX][0-9a-fA-F]+>"
syn match osimNumber "\v<[0-9]+\.[0-9]+>"
syn match osimNumber "\v<[0-9]+>"

" Wywołania funkcji oraz deklaracje symboli
syn match osimFunction "\v<[a-zA-Z_][a-zA-Z0-9_]*>\ze\s*\("
syn match osimSymbolName "\v<symbol>\s+\zs<[a-zA-Z_][a-zA-Z0-9_]*>"

" Operatory (w tym specyficzne dla OSIM: ':', '@', '->')
syn match osimOperator "->\|@\|:\|<<\|>>\|==\|!=\|<=\|>=\|&&\|||\|[+*/%=<>!&|^~+-]"

" Mapowanie na standardowe grupy kolorów Vima
hi def link osimComment    Comment
hi def link osimTodo       Todo
hi def link osimKeyword    Keyword
hi def link osimBuiltin    Special
hi def link osimBoolean    Boolean
hi def link osimType       Type
hi def link osimString     String
hi def link osimChar       Character
hi def link osimBits       Number
hi def link osimNumber     Number
hi def link osimFunction   Function
hi def link osimSymbolName Function
hi def link osimOperator   Operator

let b:current_syntax = "osim"
