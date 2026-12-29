; Undo and redo steps of tracks.

(define (new-track)
  (let ((track (gpsm-newswfile "track")))
    (write-value track 0.0)
    track))

(define (write-value track value)
  (let ((fd (sw-open (gpsm-swfile-filename track) O_RDWR)))
    (sw-write fd (f32vector value))
    (sw-close fd)
    (gpsm-invalidate-swapfile (gpsm-swfile-filename track))))

(define (value track)
  (let* ((fd (sw-open (gpsm-swfile-filename track) O_RDONLY))
	 (vec (sw-read-floatvec fd 1)))
    (sw-close fd)
    (f32vector-ref vec 0)))

; Saves an undo step of item, then writes a value to its tracks.
(define (change item new . tracks)
  (gpsm-op-prepare item)
  (for-each (lambda (track) (write-value track new)) tracks))

(define (steps item)
  (list (gpsm-op-can-undo? item) (gpsm-op-can-redo? item)))

(define (undo-fails? item)
  (catch 'glame-error
	 (lambda () (gpsm-op-undo item) #f)
	 (lambda args #t)))

(define track (new-track))
(change track 0.25 track)
(gpsm-op-undo track)
(change track 0.5 track)
(gpsm-op-undo track)
(swtest "A new operation drops the redo step"
	(lambda () (append (steps track) (list (value track))))
	'(#f #t 0.0))
(swtest "Redo after an undo that is not possible"
	(lambda ()
	  (let ((fails (undo-fails? track)))
	    (gpsm-op-redo track)
	    (append (list fails (value track)) (steps track))))
	'(#t 0.5 #t #f))

; The older undo step stays.
(swtest "A new operation above an older undo step"
	(lambda ()
	  (change track 0.75 track)
	  (gpsm-op-undo track)
	  (change track 1.0 track)
	  (gpsm-op-undo track)
	  (gpsm-op-undo track)
	  (append (steps track) (list (value track))))
	'(#f #t 0.0))

; A redo of one track is wrong after a change to its group, and the other way.
(define (new-group . tracks)
  (let ((grp (gpsm-newgrp "group")))
    (for-each (lambda (track vpos) (gpsm-item-place grp track 0 vpos))
	      tracks (iota (length tracks)))
    grp))
(define first (new-track))
(define second (new-track))
(define grp (new-group first second))
(swtest "A new operation on a group drops the redo of a track"
	(lambda ()
	  (change second 0.25 second)
	  (gpsm-op-undo second)
	  (change grp 0.5 first second)
	  (gpsm-op-undo-and-forget grp)
	  (map steps (list grp first second)))
	'((#f #f) (#f #f) (#f #f)))
(swtest "A new operation on a track drops the redo of its group"
	(lambda ()
	  (change grp 0.25 first second)
	  (gpsm-op-undo grp)
	  (change second 0.5 second)
	  (gpsm-op-undo-and-forget second)
	  (map steps (list grp first second)))
	'((#f #f) (#f #f) (#f #f)))
; The group cannot be saved without the file of the second track.
(swtest "An operation that does not start keeps the redo step"
	(lambda ()
	  (change first 0.25 first)
	  (gpsm-op-undo first)
	  (sw-unlink (gpsm-swfile-filename second))
	  (list (catch 'glame-error
		       (lambda () (gpsm-op-prepare grp) #f)
		       (lambda args #t))
		(steps first)))
	'(#t (#f #t)))

; The oldest step of a full list, which has room for 5.
(define (change-often track)
  (for-each (lambda (new) (change track new track)) '(0.25 0.5 0.75 1.0)))
; Undoes all steps of the track and returns the values between them.
(define (undo-all track)
  (let loop ((values '()))
    (if (gpsm-op-can-undo? track)
	(begin
	  (gpsm-op-undo track)
	  (loop (cons (value track) values)))
	(reverse values))))
(define a (new-track))
(define b (new-track))
(swtest "Undo of the oldest step in a full list"
	(lambda ()
	  (change a 0.5 a)
	  (change-often b)
	  (gpsm-op-undo a)
	  (append (steps a) (list (value a))))
	'(#f #t 0.0))
(swtest "Redo of the oldest step in a full list"
	(lambda ()
	  (change-often b)
	  (gpsm-op-redo a)
	  (append (steps a) (list (value a))))
	'(#t #f 0.5))
; Each undo replaces a step, so it needs no room.
(swtest "Undo in a full list keeps the oldest step"
	(lambda ()
	  (change a 0.75 a)
	  (change-often b)
	  (let ((values (undo-all b)))
	    (gpsm-op-undo a)
	    (list values (value a))))
	'((0.75 0.5 0.25 1.0) 0.5))
