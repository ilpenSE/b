;;; Major Mode for B's IR for <https://github.com/ilpenSE/b> -*- lexical-binding: t; -*-
;;; By: @ilpeN <https://github.com/ilpenSE>

(defcustom bir-indent-offset 4
  "Amount of space to indent a block (free to edit)"
  :type 'integer
  :group 'languages)

(defvar bir-syntax-table
  (let ((st (make-syntax-table)))
    (modify-syntax-entry ?/   ". 124b"  st)
    (modify-syntax-entry ?*   ". 23"   st)
    (modify-syntax-entry ?\n  "> b"    st)
    (modify-syntax-entry ?\"  "\""     st)
    (modify-syntax-entry ?\'  "\""     st)
    (modify-syntax-entry ?_   "_"      st)
    (modify-syntax-entry ?.   "_"      st)
    (modify-syntax-entry ?%   "_"      st)
    (modify-syntax-entry ?$   "_"      st)
    (modify-syntax-entry ?\\  "\\"     st)
    (modify-syntax-entry ?#   "_"      st)
    st))

(defun bir-keywords ()
  '("ldr" "str" "br" "jmp" "lea" "ret" "call" "bineq" "binnoteq"
    "binlt" "binle" "binge" "bingt" "binshl" "binshr" "binor"
    "binand" "binmod" "bindiv" "binmult" "binsub" "binadd"
    "unanot" "unaneg" "function"))

(defconst bir-label-regexp
  "^[ \t]*\\(\\(?:\\sw\\|\\s_\\)+\\):")

(defun bir-font-lock-keywords ()
  `((,bir-label-regexp 1 font-lock-function-name-face)
    (,(regexp-opt (bir-keywords) 'symbols) . font-lock-keyword-face)
    ("\\_<%\\(?:\\sw\\|\\s_\\)+" . font-lock-variable-name-face)
    ("\\_<\\$\\(?:\\sw\\|\\s_\\)+" . font-lock-function-name-face)
    ("\\_<\\(?:#[0-9]+\\|[0-9]+\\)\\_>" . font-lock-constant-face)))

(defun bir-indent-line ()
  "Indent current line"
  (let ((col (if (save-excursion
                   (beginning-of-line)
                   (looking-at-p bir-label-regexp))
                 0
               bir-indent-offset)))
    (if (<= (current-column) (current-indentation))
        (indent-line-to col)
      (save-excursion (indent-line-to col)))))

;;;###autoload
(define-derived-mode bir-mode prog-mode "B IR"
  "Major mode for B's IR"
  :syntax-table bir-syntax-table
  (setq-local font-lock-defaults '(bir-font-lock-keywords))
  (setq-local comment-start "//")
  (setq-local comment-end   "")
  (setq-local indent-line-function #'bir-indent-line)
  (setq-local imenu-generic-expression `((nil ,bir-label-regexp 1)))
  )

;;;###autoload
(add-to-list 'auto-mode-alist '("\\.ir\\'" . bir-mode))

(provide 'bir-mode)
