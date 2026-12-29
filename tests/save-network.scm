; Networks keep their contents when they are saved and loaded again.

(use-modules ((srfi srfi-1) #:select (find)))

(define (node-param node label)
  (find (lambda (p) (equal? (param-label p) label))
	(filter-params node)))
(define (load-net text)
  (eval (call-with-input-string text read) (current-module)))

; Global, because the garbage collector deletes networks without references.
(define net (net-new))
(define node (net-add-node net "pipe_in"))
(define long-text (make-string 100000 #\x))
(set-property! (node-param node "rate") "comment" long-text)
(define loaded-net (load-net (filter->string net)))
(swtest "Network larger than 64 KiB"
	(lambda ()
	  (string=? long-text
		    (get-property (node-param (car (filter-nodes loaded-net))
					      "rate")
				  "comment")))
	#t)

; String parameters.
(define strings
  (list "" "say \"hi\"" "\"" "C:\\dir\\" "two\nlines" (make-string 600 #\y)))
(define (set-and-get set-node get-node)
  (map (lambda (value)
	 (param-set! (node-param (set-node) "cmd") value)
	 (param-value (node-param (get-node) "cmd")))
       strings))
(define (first-node) (car (filter-nodes net)))
(swtest "Strings set from Scheme"
	(lambda () (set-and-get first-node first-node))
	strings)
(define (saved-node)
  (set! loaded-net (load-net (filter->string net)))
  (car (filter-nodes loaded-net)))
(swtest "Strings in a saved network"
	(lambda () (set-and-get first-node saved-node))
	strings)
