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
