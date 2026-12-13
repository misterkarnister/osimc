if exists("b:did_ftplugin")
    finish
endif
let b:did_ftplugin = 1

setlocal commentstring=#\ %s
setlocal autoindent
setlocal smartindent
setlocal expandtab
setlocal tabstop=4
setlocal shiftwidth=4

function! s:OsimOpenBrace() abort
    return "{}\<Left>"
endfunction

function! s:OsimCloseBrace() abort
    if getline('.')[col('.') - 1] ==# '}'
        return "\<Right>"
    endif
    return '}'
endfunction

function! s:OsimBackspace() abort
    let l:line = getline('.')
    let l:col = col('.')
    if l:col > 1 && l:line[l:col - 2] ==# '{' && l:line[l:col - 1] ==# '}'
        return "\<BS>\<Del>"
    endif
    return "\<BS>"
endfunction

function! s:OsimEnter() abort
    if pumvisible()
        return "\<CR>"
    endif
    let l:line = getline('.')
    let l:col = col('.')
    if l:col > 1 && l:line[l:col - 2] ==# '{' && l:line[l:col - 1] ==# '}'
        return "\<CR>\<Esc>O"
    endif
    return "\<CR>"
endfunction

inoremap <buffer> <expr> {    <SID>OsimOpenBrace()
inoremap <buffer> <expr> }    <SID>OsimCloseBrace()
inoremap <buffer> <expr> <BS> <SID>OsimBackspace()
inoremap <buffer> <expr> <CR> <SID>OsimEnter()

let b:undo_ftplugin = "setlocal commentstring< autoindent< smartindent< expandtab< tabstop< shiftwidth<"
    \ . " | silent! iunmap <buffer> {"
    \ . " | silent! iunmap <buffer> }"
    \ . " | silent! iunmap <buffer> <BS>"
    \ . " | silent! iunmap <buffer> <CR>"
