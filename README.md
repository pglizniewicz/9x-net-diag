# NetDiag

Network diagnostics for Windows 9x/ME. Runs these checks and says what to do when one
fails:

| Check | Evidence |
|---|---|
| Network adapter | a `Class=Net` key below `HKLM\Enum` with a started devnode in Config Manager, no problem code, not disabled |
| IP address | the addresses of IPHLPAPI (Windows 98 and later) or of `gethostbyname`, the DHCP lease, the TCP/IP settings |
| Protocols | the binding chain card → TCP/IP → Client for Microsoft Networks, a working Winsock, a workgroup |
| Master browser | a broadcast name query for `WORKGROUP<1D>`, node status, NetBIOS session on tcp/139, SMB1 NEGOTIATE with the dialects of Windows 9x, and the browse list that Windows itself gets through `WNetOpenEnum` |
| Gateway | ping |
| DNS | a query to each DNS server |
| WINS | a name query to each WINS server |

A master browser that offers no SMB1 dialect (Samba with `server min
protocol` above NT1, Windows 10 and later without SMB1) is reported as
such: Windows 9x cannot get the browse list from it.

## Pages

The screenshots show NetDiag on Windows 98 SE (computer WIN98SE, a
Realtek RTL8029 card, TCP/IP, NetBEUI and IPX/SPX) in an 86Box VM. A
second VM with Windows 95 OSR2 (WIN95OSR2) is on the same Ethernet
segment; its Client for Microsoft Networks is bound to TCP/IP only.

### Diagnosis

![Diagnosis page](docs/screenshots/diagnosis.png)

The checks of the table above, one row each, with the result. Details
(or a double click) shows the rows that the check read and the hint
for it. Run again repeats the checks, Open... shows a saved report,
Report... saves one. Here all checks pass; DNS and WINS are information
only: this computer has no DNS or WINS server set.

### Adapters

![Adapters page](docs/screenshots/adapters.png)

The network cards and the components bound to them, as in the Network
applet of the Control Panel: the card, the protocols bound to it, and
below each protocol the clients and services bound to it. Properties shows what NetDiag
read about the selected item.

### Browsing

![Browsing page](docs/screenshots/browsing.png)

The master browser and the browse list. One `LANA[n]` row for each
NetBIOS LANA (one per transport and card: TCP/IP, NetBEUI, NetBIOS over
IPX/SPX) with the master browser on it; then the name query for
`WORKGROUP<1D>`, the address of the master browser and its NetBIOS
names.

### Computers

![Computers page](docs/screenshots/computers.png)

Each computer of the browse list of the workgroup and whether this
computer reaches it: OK when a NetBIOS session on tcp/139, an SMB1
dialect and, when it is listed, the share list work, Warning when the only common protocol
is NetBEUI or NetBIOS over IPX/SPX or when the share list fails, Error
when there is no common protocol or tcp/139 fails. Details shows the
steps. The share list is what Network Neighborhood shows when the
computer is opened; NetDiag asks Windows for it with the Windows logon
of this computer and connects no share. When it fails, a share may
still open by its full name (`\\NAME\share`).

Listing the shares logs on to every computer of the list with the user
name and a response made from the password, in an old form that can be
cracked, and a computer where they do not match may record a failed
logon.
So NetDiag asks before the first share list of a run. "Always do this"
keeps the answer, yes or no, in `HKEY_CURRENT_USER\Software\NetDiag`
(`ListShares`, the only registry value NetDiag writes); "Ask again
before listing shares" in the system menu of the window (Alt+Space)
deletes it. The same menu has About, with the version and the address
of this repository. `/report` asks nothing and does not read that answer: it
lists the shares only with `/shares`, which sends the Windows user name
and password (as that response) to every computer of the list. The row
`Shares.Listing` of the Browsing page tells which answer the run used.
`/shares` without `/report`, or with `/open`, is a bad command line. In the screenshot WIN95OSR2 is OK over
TCP/IP; NetBEUI shows `no` and IPX `no?`, because its Client is not
bound to those protocols.

The columns TCP/IP, NetBEUI and IPX of the Computers page compare the
protocols of the two computers. A protocol is common when the name of
the other computer answers on it and Client for Microsoft Networks is
bound to it here (Control Panel > Network, the Bindings of the
protocol):

    yes       common
    no        bound here, the other computer does not answer on it
    no?       IPX: no answer through NetBIOS over IPX/SPX; sharing over
              IPX/SPX without NetBIOS is not checked
    unbound   the other computer answers on it, the Client here is not
              bound to it
    error     TCP/IP: the name answers, the session or SMB1 does not
    none      not on the network card here, so the other side is unknown
    n/a       not asked (TCP/IP not working, no NetBIOS LANA for it)

The row of this computer shows its own protocols. A computer that
shares no protocol with this one is not in its browse list, so it is not
on the page at all: run NetDiag on a computer that has all the protocols
to see both. On Windows 95 a computer shares files only on the
protocols that its Client is bound to as well: with the Client unbound
from NetBEUI, File and Printer Sharing stays bound to it, but the name
does not answer there.

### System

![System page](docs/screenshots/system.png)

The Windows version, the versions of the network files and the registry
settings.

## Use

    NETDIAG                       window; the checks start at once
    NETDIAG /report FILE          run the checks, write the report, no window
    NETDIAG /report FILE /shares  the same, and list the shares of the
                                  computers: sends your user name and
                                  password to every computer of the list
    NETDIAG /open FILE            show a saved report, run nothing
    NETDIAG FILE                  the same (a report dropped on the program)
    NETDIAG /open IN /report OUT  read a report and write it again

A saved report (Report..., or `/report`) can be opened again with
Open... or `/open`: the window then shows what the computer of the
report showed, with its name and the time of the run in the caption and
the status line; nothing is checked until Run again. Reports of format 1
(before the Computers page) open too; their tree comes from the section
names. A report keeps the text in the code page of the Windows that
wrote it: a Polish report shows wrong letters on an English Windows.

Exit codes: 0 done, 1 bad command line, 2 report not written, 3 out of
memory, 4 the window could not be created, 5 report not read (`/open`).

The program imports only DLLs of Windows 95 RTM; the network DLLs
(`WSOCK32`, `MPR`, `IPHLPAPI`, `ICMP`) are loaded at run time, so that a
missing one is a finding, not a load error.

## Build

Open Watcom v2 (`make toolchain` downloads the snapshot 2026-10-01
into `.cache/watcom` and checks its SHA-256), GNU make, Python 3 and
`mingw-objdump` for the import gate.

    make            # build/netdiag.exe, import gate, source lint

Assumptions about Windows 9x and where they were confirmed:
[docs/VERIFY.md](docs/VERIFY.md). Planned work: [docs/TODO.md](docs/TODO.md).

## License

The code of NetDiag is under the MIT license, see [LICENSE](LICENSE).

`netdiag.exe` also contains the C runtime library of Open Watcom, linked
statically. That part is not under the MIT license but under the Sybase
Open Watcom Public License 1.0; its source code is available under that
license from https://github.com/open-watcom/open-watcom-v2. The program
says the same in About and in the Comments of its version information.
