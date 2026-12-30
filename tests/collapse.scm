; Collapsing nodes into a network, and expanding it again.

(use-modules (ice-9 regex) (srfi srfi-1))

(define (add net plugin name)
  (filter-add-node net (filter-new (plugin-get plugin)) name))
(define (names net) (sort (map filter-name (filter-nodes net)) string<?))
; The variable of a node is its name, as #{node name}#.
(define (connections net)
  (sort (map (lambda (m)
	       (regexp-substitute/global #f "#\\{node ([^}]*)\\}#"
		 (match:substring m) 'pre 1 'post))
	     (list-matches "filter-connect [^)]*" (filter->string net)))
	string<?))
(define (port-labels filter) (map port-label (filter-ports filter)))
(define (expand sub)
  (filter-expand sub)
  (filter-delete sub))

; Global, because the garbage collector deletes networks without references.
(define net (filter-new))
(define a (add net "sine" "a"))
(define b (add net "volume-adjust" "b"))
(define c (add net "volume-adjust" "c"))
(filter-connect a "out" b "in")
(filter-connect b "out" c "in")
(define before (connections net))

; The pipes stay at the ports of the innermost nodes.
(define subs '())
(define (collapse nodes)
  (set! subs (cons (filter-collapse "sub" nodes) subs)))
(collapse (list b c))
(collapse (list (car subs)))
(collapse (list (car subs)))
(swtest "Collapse three times"
	(lambda () (list (names net) (connections net)))
	'(("a" "sub")
	  ("filter-connect a \"out\" sub \"sub-1::sub::b::in\""
	   "filter-connect b \"out\" c \"in\"")))
(for-each expand subs)
(swtest "Expand three times"
	(lambda () (list (names net) (connections net)))
	(list '("a" "b" "c") before))

; A port of a node that is not there any more.
(define net (filter-new))
(define a (add net "extend" "a"))
(define b (add net "mix" "b"))
(filter-connect a "out" b "in")
(define sub (filter-collapse "sub" (list a)))
(filter-delete a)
(swtest "Collapse a port that leads nowhere"
	(lambda () (port-labels (filter-collapse "outer" (list sub)))) '())

; Both networks have a node "n".
(define net (filter-new))
(define s (add net "sine" "s"))
(define t (add net "sine" "t"))
(define inner (add net "extend" "n"))
(filter-connect t "out" inner "in")
(define sub (filter-collapse "sub" (list inner)))
(define outer (add net "extend" "n"))
(filter-connect s "out" outer "in")
(filternetwork-add-input net sub "n::in" "external" "")
(expand sub)
(swtest "Expand a node with a name that is in use"
	(lambda () (list (names net) (connections net)))
	'(("n" "n-1" "s" "t")
	  ("filter-connect s \"out\" n \"in\""
	   "filter-connect t \"out\" n-1 \"in\"")))
(filter-collapse "sub" (list inner outer))
(swtest "Collapse both nodes"
	(lambda () (connections net))
	'("filter-connect s \"out\" sub \"n::in\""
	  "filter-connect t \"out\" sub \"n-1::in\""))

; Ports that the network offers as its own.
(define (external net)
  (map (lambda (port)
	 (list (port-label port) (get-property port "_node")
	       (get-property port "_label")))
       (filter-ports net)))
(swtest "Collapse a node behind an external port"
	(lambda () (external net)) '(("external" "sub" "n-1::in")))
(define net (filter-new))
(define a (add net "volume-adjust" "a"))
(define b (add net "volume-adjust" "b"))
(filternetwork-add-input net a "in" "left" "")
(filternetwork-add-input net a "in" "right" "")
(filternetwork-add-output net b "out" "out" "")
(define before (external net))
(define sub (filter-collapse "sub" (list a b)))
(swtest "Keep external ports without a pipe"
	(lambda () (external net))
	'(("out" "sub" "b::out") ("right" "sub" "a::in")
	  ("left" "sub" "a::in")))
(expand sub)
(swtest "Restore external ports" (lambda () (external net)) before)

; Copying and loading connect the pipe to the port of the collapsed node.
(define net (filter-new))
(define a (add net "sine" "a"))
(define b (add net "mix" "b"))
(define c (add net "drop" "c"))
(define pipe (filter-connect a "out" b "in"))
(filter-connect b "out" c "in")
(define (pipe-values net)
  (define (node name)
    (find (lambda (n) (string=? (filter-name n) name)) (filter-nodes net)))
  (sort (map (lambda (param) (list (param-label param) (param-value param)))
	     (pipe-dest-params
	      (car (port-pipes (car (filter-ports (node "a")))))))
	(lambda (x y) (string<? (car x) (car y)))))
(for-each (lambda (param)
	    (if (string=? (param-label param) "gain")
		(param-set! param 0.5)))
	  (pipe-dest-params pipe))
(define values '(("gain" 0.5) ("offset" 0.0)))
(filter-collapse "outer" (list (filter-collapse "sub" (list b c))))
(define copy (filter-new net))
(swtest "Copy a pipe into a collapsed node"
	(lambda () (pipe-values copy)) values)
(define loaded
  (eval (call-with-input-string (filter->string net) read)
	(interaction-environment)))
(swtest "Load a pipe into a collapsed node"
	(lambda () (pipe-values loaded)) values)
(swtest "Run both"
	(lambda () (for-each net-run (list copy loaded)) 'finished) 'finished)
