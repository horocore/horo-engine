# Previewing physical material edits

Open one `PhysicsMaterialEditSession` per selected material on the editor
owner thread. Pass the validated immutable source to `Open`. Build a draft
from its descriptor and change only editable values and combine modes.
`Edit` validates the entire draft before replacing it. An invalid edit leaves
the previous preview intact.

`Preview` takes the material on the other side of a contact. The returned
values show the original and proposed contact coefficients from the same
combine rules used by Physics. In a self-contact the proposed material
applies on both sides. A conflicting copy of the same identity requires a
reload. The result owns its evidence and remains readable after `Close`.

`Reset` discards pending values. To save, read the current source again and
supply it with a distinct nonzero host-issued revision to `PrepareSave`.
The host must recheck freshness at publication and open a fresh session
after a successful write. The session itself never updates the catalog,
writes files, mutates a play world or starts a solver. This coefficient
preview does not predict trajectories, penetration or solver impulses.
