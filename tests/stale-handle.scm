; A filter handle used after filter-delete.

(define node (filter-new (plugin-get "null")))
(filter-delete node)

(define (use-stale proc)
  (lambda ()
    (catch 'glame-error
	   (lambda () (proc node))
	   (lambda args 'error))))

(swtest "Name of a deleted filter" (use-stale filter-name) 'error)
(swtest "Parameters of a deleted filter" (use-stale filter-params) 'error)
(swtest "Second delete" (use-stale filter-delete) 'error)
(gc)
(swtest "Printing a deleted filter"
	(lambda () (object->string node)) "#<deleted filter>")

; Parameters, ports and pipes that are gone. They do not keep their filter, so
; the garbage collector can delete it first.

(use-modules (srfi srfi-1))

(define (add net plugin name)
  (filter-add-node net (filter-new (plugin-get plugin)) name))

(define (new-param) (car (filter-params (filter-new (plugin-get "mix")))))
(define (new-port) (car (filter-ports (filter-new (plugin-get "mix")))))
(define (new-pipe)
  (let ((net (filter-new)))
    (filter-connect (add net "sine" "source") "out"
		    (add net "mix" "dest") "in")))

(define (fails? proc object)
  (catch 'glame-error
	 (lambda () (proc object) #f)
	 (lambda args #t)))

(define param-uses
  (list param-label param-value param->string param-delete
	(lambda (param) (param-set! param 1))
	(lambda (param) (get-property param "x"))
	(lambda (param) (set-property! param "x" "y"))))
(define port-uses
  (list port-label port-params port-pipes port-delete
	(lambda (port) (get-property port "x"))
	(lambda (port) (set-property! port "x" "y"))))
(define pipe-uses
  (list pipe-sample? pipe-fft? pipe-ssp? pipe-samplerate pipe-position
	pipe-source-params pipe-dest-params pipe-delete))

(define (all-fail? uses object)
  (every (lambda (use) (fails? use object)) uses))

; Guile scans the stack conservatively, so a few filters may survive.
(define (collected new uses)
  (let ((objects (map (lambda (i) (new)) (iota 50))))
    (gc)
    (for-each object->string objects)
    (any (lambda (object) (all-fail? uses object)) objects)))
(swtest "Parameter of a collected filter"
	(lambda () (collected new-param param-uses)) #t)
(swtest "Port of a collected filter"
	(lambda () (collected new-port port-uses)) #t)
(swtest "Pipe of a collected network"
	(lambda () (collected new-pipe pipe-uses)) #t)

; Other handles of an object that was deleted.
(define net (filter-new))
(define source (add net "sine" "source"))
(define dest (add net "mix" "dest"))
(define pipe (filter-connect source "out" dest "in"))
(define pipe-param (car (pipe-dest-params pipe)))
(define port
  (find (lambda (port) (string=? (port-label port) "in")) (filter-ports dest)))
(define port-param (car (port-params port)))
(define param (car (filter-params dest)))
(pipe-delete (car (port-pipes port)))
(swtest "Deleted pipe" (lambda () (all-fail? pipe-uses pipe)) #t)
(swtest "Parameter of a deleted pipe"
	(lambda () (all-fail? param-uses pipe-param)) #t)
(define other-port (find (lambda (p) (equal? p port)) (filter-ports dest)))
(port-delete other-port)
(swtest "Deleted port" (lambda () (all-fail? port-uses port)) #t)
(swtest "Parameter of a deleted port"
	(lambda () (all-fail? param-uses port-param)) #t)
(filter-delete net)
(swtest "Parameter of a deleted network"
	(lambda () (all-fail? param-uses param)) #t)
(swtest "Printing a deleted parameter"
	(lambda () (object->string param)) "#<deleted param>")

; A deleted handle must not be notified when its object goes.
(define node (filter-new (plugin-get "mix")))
(for-each (lambda (i) (filter-params node) (filter-ports node)) (iota 50))
(gc)
(filter-delete node)

; Groups and tracks: other handles, those in a group, and children.
(define grp (gpsm-newgrp "group"))
(gpsm-item-place (gpsm-root) grp 0 (gpsm-item-vsize (gpsm-root)))
(define track (gpsm-newswfile "track"))
(gpsm-item-place grp track 0 0)
(define other-grp (gpsm-item-parent track))
(define other-track (car (gpsm-grp-items grp)))
(swtest "Two handles of a track" (lambda () (equal? track other-track)) #t)
(define item-uses
  (list gpsm-item-label gpsm-item-parent gpsm-item-hsize gpsm-grp-items
	gpsm-swfile-filename gpsm-op-undo gpsm-item-remove gpsm-item-destroy
	(lambda (item) (gpsm-item-set-label! item "x"))
	(lambda (item) (gpsm-normalize item 0 1 1.0))))
(gpsm-item-destroy other-grp)
(swtest "Destroyed group"
	(lambda ()
	  (and (all-fail? item-uses grp) (all-fail? item-uses other-grp)))
	#t)
(swtest "Track in a destroyed group"
	(lambda ()
	  (and (all-fail? item-uses track) (all-fail? item-uses other-track)))
	#t)
(swtest "Printing a destroyed track"
	(lambda () (object->string track)) "#< destroyed gpsm item >")

; As above, the collector must not touch the destroyed item, nor the other way.
(define grp (gpsm-newgrp "group"))
(for-each (lambda (i) (gpsm-item-place grp (gpsm-newswfile "track") 0 i))
	  (iota 50))
(for-each (lambda (i) (gpsm-grp-items grp)) (iota 50))
(gc)
(gpsm-item-destroy grp)
(gc)
