;;; Major Mode for B programming language -*- lexical-binding: t; -*-
;;; By: @ilpeN <https://github.com/ilpenSE>

(defcustom b-indent-offset 2
  "Amount of space to indent a block (free to edit)"
  :type 'integer
  :group 'languages)

(defvar b-syntax-table
  (let ((st (make-syntax-table)))
    (modify-syntax-entry ?/   ". 14b"  st)
    (modify-syntax-entry ?*   ". 23"   st)
    (modify-syntax-entry ?\"  "\""     st)
    (modify-syntax-entry ?\'  "\""     st)
    (modify-syntax-entry ?_   "_"      st)
    (modify-syntax-entry ?\\  "."      st)
    st))

;; Make * character in literals escape
(defun b-syntax-propertize (start end)
  (goto-char start)
  (while (and (< (point) end) (search-forward "*" end t))
    (when (nth 3 (save-excursion (syntax-ppss (match-beginning 0))))
      (put-text-property (match-beginning 0) (point)
                         'syntax-table (string-to-syntax "\\"))
      (unless (eobp) (forward-char 1)))))

(defun b-keywords ()
  '("auto" "if" "else" "extrn" "while" "goto" "switch" "case" "return"))

(defun b-font-lock-keywords ()
  (list
   `(,(regexp-opt (b-keywords) 'symbols) . font-lock-keyword-face)
   `("\\([a-zA-Z_][a-zA-Z0-9_]*\\)\\s-*(" (1 font-lock-function-name-face))
   ))

(defun b-indent-line ()
  "Indent current line."
  (interactive)
  (let ((indent (save-excursion
                  (back-to-indentation)
                  (let ((depth (car (syntax-ppss))))
                    (cond
                     ((looking-at-p "\\(?:case\\|default\\)\\_>")
                      (* b-indent-offset (max 0 (1- depth))))
                     ((looking-at-p "\\(?:\\sw\\|\\s_\\)+[ \t]*:") 0)
                     (t
                      (when (looking-at-p "[]})]")
                        (setq depth (1- depth)))
                      (* b-indent-offset (max 0 depth))))))))
    (if (<= (current-column) (current-indentation))
        (indent-line-to indent)
      (save-excursion (indent-line-to indent)))))

;;;###autoload
(define-derived-mode b-mode prog-mode "B"
  "Major mode for B programming language"
  :syntax-table b-syntax-table
  (setq-local font-lock-defaults '(b-font-lock-keywords))
  (setq-local syntax-propertize-function #'b-syntax-propertize)
  (setq-local comment-start "/* ")
  (setq-local comment-end   " */")
  (setq-local indent-line-function #'b-indent-line)
  )

;;;###autoload
(add-to-list 'auto-mode-alist '("\\.b\\'" . b-mode))

(provide 'b-mode)
