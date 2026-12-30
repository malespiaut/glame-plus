; Nodes that live for longer than the network they were removed from.

(use-modules (srfi srfi-1))

(define (add net plugin name)
  (filter-add-node net (filter-new (plugin-get plugin)) name))

(define (fails? proc)
  (catch 'glame-error
	 (lambda () (proc) #f)
	 (lambda args #t)))

(define net (filter-new))
(define source (add net "sine" "source"))
(define dest (add net "volume-adjust" "dest"))
(filter-remove source)
(filter-remove dest)
(filter-delete net)
(swtest "Connect removed nodes"
	(lambda ()
	  (fails? (lambda () (filter-connect source "out" dest "in")))) #t)
(swtest "Collapse removed nodes"
	(lambda ()
	  (fails? (lambda () (filter-collapse "sub" (list source dest))))) #t)

(define net (filter-new))
(filter-add-node net source "first")
(filter-add-node net dest "dest")
(filter-connect source "out" dest "in")
(filter-remove source)
(filter-add-node net source "again")
(define pipe (filter-connect source "out" dest "in"))
(swtest "Add removed nodes again"
	(lambda () (map filter-name (filter-nodes net))) '("dest" "again"))

; The source is then two networks deep, and the pipe one.
(define parent (filter-new))
(filter-collapse "inner" (list source))
(filter-add-node parent net "net")
(filter-remove net)
(filter-delete parent)
(pipe-delete pipe)
(swtest "Delete a pipe of a removed network"
	(lambda () (append-map port-pipes (filter-ports source))) '())
(filter-delete source)

; The pipes of a collapsed node are at the ports inside of it.
(define (pipes-after-remove depth)
  (let* ((net (filter-new))
	 (source (add net "sine" "source"))
	 (middle (add net "volume-adjust" "middle"))
	 (inside (add net "volume-adjust" "inside"))
	 (dest (add net "volume-adjust" "dest")))
    (filter-connect source "out" middle "in")
    (filter-connect middle "out" inside "in")
    (filter-connect inside "out" dest "in")
    (let loop ((nodes (list middle inside)) (i 0))
      (if (< i depth)
	  (loop (list (filter-collapse "sub" nodes)) (+ i 1))
	  (begin
	    (filter-remove (car nodes))
	    (gc)
	    (let ((pipes (map (lambda (node)
				(length (append-map port-pipes
						    (filter-ports node))))
			      (list source middle inside dest))))
	      ; Guile can collect a network after its last use, and then the
	      ; nodes in it are gone too. So use both of them until here.
	      (filter-delete (car nodes))
	      (filter-delete net)
	      pipes))))))
(swtest "Remove a collapsed node with its outer pipes"
	(lambda () (pipes-after-remove 1)) '(0 1 1 0))
(swtest "Remove a node two networks deep with its outer pipes"
	(lambda () (pipes-after-remove 2)) '(0 1 1 0))

; Nodes added to a plugin later are not marked as parts of it, so x is not.
(define net (filter-new))
(define dest (add net "volume-adjust" "dest"))
(glame_create_plugin net "remove-node")
(define free (add net "volume-adjust" "free"))
(define x (add net "mix" "x"))
(filter-connect x "out" dest "in")
(define sub (filter-collapse "sub" (list x free)))
(filter-connect free "out" x "in")
(filter-remove x)
(swtest "Keep a node with a pipe that a plugin needs"
	(lambda ()
	  (list (map filter-name (filter-nodes sub))
		(length (append-map port-pipes (filter-ports x)))))
	'(("x" "free") 2))

; Guile scans the stack conservatively, so a few handles may survive.
(define (node-of-old-net i)
  (let* ((net (filter-new))
	 (node (add net "sine" "node")))
    ; Other handles of the same node.
    (filter-nodes net)
    (filter-remove node)
    (filter-delete net)
    node))
(define nodes (map node-of-old-net (iota 50)))
(gc)
(swtest "Keep a removed node until its last handle goes"
	(lambda () (delete-duplicates (map filter-name nodes))) '("node"))
(set! nodes #f)
(gc)
