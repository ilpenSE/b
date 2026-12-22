if exists("b:current_syntax")
  finish
endif

syn keyword bKeyword auto extrn if else while switch case goto return

" Comments
syn region bComment start="/\*" end="\*/"

" String, char and escape
syn match  bEscape "\*." contained
syn region bString start=+"+ skip=+\*.+ end=+"+ contains=bEscape
syn region bChar   start=+'+ skip=+\*.+ end=+'+ contains=bEscape

syn match bNumber "\<\d\+\>"

hi def link bKeyword Keyword
hi def link bComment Comment
hi def link bString  String
hi def link bChar    Char
hi def link bEscape  SpecialChar
hi def link bNumber  Number

let b:current_syntax = "blang"
