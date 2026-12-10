# To do

## Computers that are not in the browse list

The Computers page lists the computers of the browse list of this
computer. Its browser keeps only the computers announced on protocols
that Client for Microsoft Networks is bound to here. A computer that
shares no protocol with this one is therefore not on the page at all:
on the OSR2 VM with the Client bound only to TCP/IP, WIN98SE (sharing
on NetBEUI and IPX only) was missing (VERIFY.md item 23, fourth pair).
Today only a computer that has all the protocols shows both.

Idea: on each NetBEUI and NetBIOS over IPX/SPX LANA that the Client is
not bound to, add a unique name of our own (NCBADDNAME), post an
NCBDGRECV on it, send a browser AnnouncementRequest (mailslot
`\MAILSLOT\BROWSE`, opcode 2, ResponseName = our name) to the workgroup
group name and collect the HostAnnouncements; the servers answer after
a random delay of up to 30 s. Delete the name (NCBDELNAME) afterwards.
Add the computers found so to the page, marked as not in the browse
list, with the protocols they answered on.

Open questions:

- Adding a NetBIOS name is a change on the network, the first one of
  NetDiag (until now it only reads); decide whether to ask first or to
  allow it only with a command-line switch.
- Whether Windows 95 and 98 answer an AnnouncementRequest addressed to a
  name that is not the master browser's, and on which group name
  (`WORKGROUP<00>` or `<1D>`); check on the VM pair with a capture.
- The 30 s wait per run, in parallel on all such LANAs.
