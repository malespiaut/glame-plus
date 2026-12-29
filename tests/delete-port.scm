; Ports of collapsed networks. Their pipes are at the ports inside.

(use-modules (srfi srfi-1))

(define (add net plugin name)
  (filter-add-node net (filter-new (plugin-get plugin)) name))

(define (ports-of node input?)
  (filter (lambda (port)
	    (string-suffix? (if input? "in" "out") (port-label port)))
	  (filter-ports node)))

(define (nr-pipes node)
  (length (append-map port-pipes (filter-ports node))))

; Connects source to middle to dest, collapses middle depth times, and calls
; proc with the network and the collapsed nodes, the outermost first.
(define (with-collapsed depth proc)
  (let* ((net (filter-new))
	 (source (add net "sine" "source"))
	 (middle (add net "volume-adjust" "middle"))
	 (dest (add net "volume-adjust" "dest")))
    (filter-connect source "out" middle "in")
    (filter-connect middle "out" dest "in")
    (let loop ((nodes (list middle)) (i 0))
      (if (< i depth)
	  (loop (cons (filter-collapse "sub" (list (car nodes))) nodes)
		(+ i 1))
	  (proc net nodes)))
    ; Reads the ports of all pipes.
    (filter->string net)
    (let ((counts (map nr-pipes (list source middle dest))))
      (filter-delete net)
      counts)))

(define (delete-port node input?)
  (for-each port-delete (ports-of node input?)))

(define (pipes-after-delete depth input?)
  (with-collapsed depth
    (lambda (net nodes) (delete-port (car nodes) input?))))

(for-each
  (lambda (depth)
    (swtest (string-append "Delete an input, depth " (number->string depth))
	    (lambda () (pipes-after-delete depth #t)) '(0 1 1))
    (swtest (string-append "Delete an output, depth " (number->string depth))
	    (lambda () (pipes-after-delete depth #f)) '(1 1 0)))
  '(1 2))

; The outer port then leads nowhere, but still has its pipe.
(define (pipes-after-both input?)
  (with-collapsed 2
    (lambda (net nodes)
      (delete-port (cadr nodes) input?)
      (delete-port (car nodes) input?))))
(swtest "Delete an input after the one it leads to"
	(lambda () (pipes-after-both #t)) '(0 1 1))
(swtest "Delete an output after the one it leads to"
	(lambda () (pipes-after-both #f)) '(1 1 0))

; A running network needs its pipes.
(swtest "Keep the ports of a running network"
	(lambda ()
	  (with-collapsed 2
	    (lambda (net nodes)
	      (let ((context (filter-launch net)))
		(delete-port (car nodes) #t)
		(delete-port (car nodes) #f)
		(filter-terminate context)))))
	'(1 2 1))
