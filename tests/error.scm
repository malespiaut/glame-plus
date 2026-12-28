; The session survives errors, from Scheme as well as from GLAME.

(define before 42)
(car 'not-a-pair)
(net-add-node (net-new) "no such plugin")
(swtest "Session after errors" (lambda () before) 42)
