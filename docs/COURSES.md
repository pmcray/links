# Course files

A course is a text file with one directive per line. `#` starts a comment.
Distances are yards and angles are degrees clockwise. `x` runs right and `z` runs
up the hole, so the tee is normally `0,0`. Try a file with `./skerry --course my.course`.

| Directive | Meaning |
| --- | --- |
| `course "Name"` | Course title |
| `hole "Name" par 4` | Starts a hole (up to 18) |
| `route 0,0 0,190 22,372` | 2 to 8 points from tee to green, joined by a smooth curve. Required |
| `green 14 17 10` | Green radii and rotation; it sits at the end of the route. Required |
| `pin 3 4` | Pin offset from the centre of the green |
| `fairway 95 345 46` | Start and end distance along the route, and width. Omit on par 3s |
| `bunker x z rx rz angle` | Sand (up to 12) |
| `pond x z rx rz angle` | Water (up to 12). It never cuts into a tee or green |
| `island 95` | Land on each side of the route before the sea |
| `relief 5` | Hilliness; 5 is gentle, 13 is steep |
| `trees 90` | Number of trees, bushes and stones (up to 600) |

Mistakes are reported with the file name and line number.
