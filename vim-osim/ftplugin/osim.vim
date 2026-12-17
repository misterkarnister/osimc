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
setlocal indentexpr=OsimIndent(v:lnum)
setlocal indentkeys+=0},0=elif,0=else,0=break,0=continue
setlocal formatoptions-=c
setlocal formatoptions-=r
setlocal formatoptions-=o

function! s:OsimShiftWidth() abort
    return &l:shiftwidth > 0 ? &l:shiftwidth : &l:tabstop
endfunction

function! s:OsimProtected() abort
    let l:name = synIDattr(synID(line('.'), col('.'), 1), 'name')
    return l:name =~# 'String\|Character\|Comment'
endfunction

function! s:OsimBlockIndent(lnum) abort
    let l:depth = 0
    let l:n = a:lnum - 1
    while l:n > 0
        let l:text = substitute(getline(l:n), '#.*$', '', '')
        let l:opens = strlen(substitute(l:text, '[^{]', '', 'g'))
        let l:closes = strlen(substitute(l:text, '[^}]', '', 'g'))
        let l:depth += l:opens - l:closes
        if l:depth == 1 && l:opens > 0
            return indent(l:n)
        endif
        let l:n -= 1
    endwhile
    return 0
endfunction

function! OsimIndent(lnum) abort
    if a:lnum <= 1
        return 0
    endif
    let l:line = getline(a:lnum)
    if l:line =~# '^\s*}'
        return s:OsimBlockIndent(a:lnum)
    endif
    let l:prev = getline(a:lnum - 1)
    if l:prev =~# '{\s*$'
        return indent(a:lnum - 1) + s:OsimShiftWidth()
    endif
    if l:line =~# '^\s*\(elif\|else\)\>'
        return s:OsimBlockIndent(a:lnum)
    endif
    return indent(a:lnum - 1)
endfunction

function! s:OsimBlockLine() abort
    let l:prefix = getline('.')[:col('.') - 2]
    if l:prefix =~# '^\s*\(struct\|enum\|map\|symbol\)\s\+\S'
        return 1
    endif
    if l:prefix =~# '^\s*\(if\|elif\|else\|switch\|while\|for\|foreach\|asm\)\s*$'
        return 1
    endif
    return 0
endfunction

function! s:OsimOpenBrace() abort
    if s:OsimProtected() || !s:OsimBlockLine()
        return "{}\<Left>"
    endif
    let l:indent = matchstr(getline('.'), '^\s*')
    let l:body = l:indent . repeat(' ', s:OsimShiftWidth())
    return "{\<CR>\<CR>\<C-O>:call setline(line('.') - 1, " . string(l:body) . ")\<CR>"
        \ . "\<C-O>:call setline(line('.'), " . string(l:indent . '}') . ")\<CR>\<Up>\<End>"
endfunction

function! s:OsimCloseBrace() abort
    let l:line = getline('.')
    let l:col = col('.')
    if l:col <= strlen(l:line) && l:line[l:col - 1] ==# '}'
        return "\<Right>"
    endif
    if l:line =~# '^\s*$' && getline(line('.') + 1) =~# '^\s*}$'
        return "\<C-O>dd\<End>"
    endif
    return '}'
endfunction

function! s:OsimBackspace() abort
    let l:line = getline('.')
    let l:col = col('.')
    if !s:OsimProtected() && l:col > 1 && l:col <= strlen(l:line) &&
        \ l:line[l:col - 2] ==# '{' && l:col <= strlen(l:line) && l:line[l:col - 1] ==# '}'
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
    if !s:OsimProtected() && l:col > 1 && l:col <= strlen(l:line) &&
        \ l:line[l:col - 2] ==# '{' && l:line[l:col - 1] ==# '}'
        return "\<CR>\<Esc>O"
    endif
    return "\<CR>"
endfunction

inoremap <silent><expr> <buffer> { <SID>OsimOpenBrace()
inoremap <silent><expr> <buffer> } <SID>OsimCloseBrace()
inoremap <silent><expr> <buffer> <BS> <SID>OsimBackspace()
inoremap <silent><expr> <buffer> <CR> <SID>OsimEnter()

let b:undo_ftplugin = "setlocal commentstring< autoindent< smartindent< expandtab< tabstop< shiftwidth< indentexpr< indentkeys< formatoptions<"
    \ . " | silent! iunmap <buffer> {"
    \ . " | silent! iunmap <buffer> }"
    \ . " | silent! iunmap <buffer> <BS>"
    \ . " | silent! iunmap <buffer> <CR>"
