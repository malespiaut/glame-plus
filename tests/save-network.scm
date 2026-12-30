; Networks keep their contents when they are saved and loaded again.

(use-modules ((srfi srfi-1) #:select (append-map find last)))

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

; Names of nodes, and values of properties, can be any text.
(define texts
  (list "Bass Boost" "net" "filter-add-node" "p" "#t" "1" "" "(a) ; 'b"
	"}#" "say \"hi\"" "C:\\dir\\" "two\nlines"))
(define net (net-new))
(define (add-volume name)
  (let ((node (filter-add-node net (filter-new (plugin-get "volume-adjust"))
			       name)))
    (set-property! node "comment" name)
    (filternetwork-add-param net node "factor" (string-append "p" (number->string
      (length (filter-nodes net)))) "")
    node))
(swtest "Names in a saved network"
	(lambda ()
	  (nodes-connect (map add-volume texts))
	  (set! loaded-net (load-net (filter->string net)))
	  (map (lambda (name)
		 (let ((node (find (lambda (n) (equal? (filter-name n) name))
				   (filter-nodes loaded-net))))
		   (list (get-property node "comment")
			 (length (append-map port-pipes (filter-ports node))))))
	       texts))
	(map (lambda (text)
	       (list text (if (member text (list (car texts) (last texts)))
			      1 2)))
	     texts))

; A network inside can have no nodes.
(define net (net-new))
(define sub (net-new))
(filter-add-node net sub "sub")
(filter-delete (net-add-node sub "noise"))
(define (add-to-sub)
  (net-add-node (car (filter-nodes loaded-net)) "noise")
  (string? (filter->string loaded-net)))
(swtest "Empty network in a saved network"
	(lambda ()
	  (set! loaded-net (load-net (filter->string net)))
	  (list (equal? (filter->string loaded-net) (filter->string net))
		(begin (net-run loaded-net) #t)
		(add-to-sub)))
	'(#t #t #t))
