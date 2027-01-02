# Decoder

Recovers standardized transmitted information from an acquired sample stream.
This context begins where the Probe context ends: when modulation is
interpreted as synchronization identities, symbols or bits, messages, or
audio. It owns the vocabulary of that interpretation across technologies and
says nothing about how samples were acquired or how signal quality is judged.

## Language

**Transmitted information**:
Content recovered by interpreting a technology's standardized modulation,
including synchronization identity, symbols or bits, messages, and audio.
_Avoid_: Signal activity, signal quality, carrier measurement

**Mode S frame**:
One complete Mode S transmission recovered from the sample stream: a preamble
followed by either 56 or 112 data bits.
_Avoid_: Packet, sample block, burst

**Preamble**:
The fixed pulse pattern at the start of a Mode S frame that marks where a frame
begins and anchors bit timing.
_Avoid_: Sync word, header, sample marker

**Pulse-position bit**:
One Mode S data bit recovered by comparing signal magnitude in the first versus
second half of a fixed interval; energy-first is a one, energy-second is a zero.
_Avoid_: Symbol, I/Q pair, sample

**Downlink format**:
The 5-bit type code at the start of a Mode S frame that determines its length
and how its bits are interpreted.
_Avoid_: Message type, opcode, DF number

**Extended squitter**:
The 112-bit downlink-format-17/18 Mode S frame that carries ADS-B data an
aircraft broadcasts unprompted.
_Avoid_: ADS-B packet, long frame

**Message CRC**:
The 24-bit parity trailing every Mode S frame, checked to accept or reject a
frame; a nonzero remainder means the frame is dropped.
_Avoid_: Checksum, hash, FCS

**ICAO address**:
The 24-bit identifier of the transmitting aircraft, used as the key that groups
messages from the same aircraft.
_Avoid_: Tail number, callsign, aircraft id

**Callsign**:
The flight identification string carried in an identification extended squitter.
_Avoid_: Registration, tail number, ICAO address

**Barometric altitude**:
The pressure altitude decoded from an airborne-position extended squitter.
_Avoid_: Height, elevation, GPS altitude

**Ground velocity**:
The aircraft's speed and heading over the ground decoded from a velocity
extended squitter.
_Avoid_: Airspeed, groundspeed vector

**CPR position**:
A latitude/longitude fix decoded from the Compact Position Reporting fields of
airborne-position frames.
_Avoid_: GPS fix, coordinate, waypoint

**Even/odd frame**:
The two CPR encodings an aircraft alternates between; one of each, close in
time, is required to decode an unambiguous global position.
_Avoid_: Frame parity, phase

**Position pairing cache**:
The minimal per-ICAO memory of the most recent even and odd frame, kept only
long enough to decode a position; it is not a tracked aircraft record.
_Avoid_: Aircraft table, track, state store

**Decoded message**:
A validated Mode S frame parsed into its meaningful fields (ICAO address,
downlink format, and any decoded callsign / altitude / velocity / position).
_Avoid_: Signal activity, detection, raw frame

**Message log**:
The bounded, newest-first list of recently decoded messages shown to the user;
older entries fall off as new ones arrive.
_Avoid_: Queue, history buffer, aircraft table

**Frame trace**:
The intermediate demodulation data kept for one recovered Mode S frame so the
decode can be seen: where the frame was found, how far each pulse-position bit
stood from its decision boundary, and the magnitudes behind both.
_Avoid_: Capture, recording, snapshot

**Preamble score**:
How well the magnitude pattern at one sample offset matches the four-pulse Mode
S preamble; the evidence behind accepting a frame, expressed as a number.
_Avoid_: Correlation (the GSM training-sequence term), coherence (a Probe term
for tone-likeness)

**Decision margin**:
How far a pulse-position bit's two half-interval magnitudes stood apart,
relative to their sum; the confidence behind one hard bit decision.
_Avoid_: Soft symbol, SNR, amplitude

**Decode funnel**:
The counts of what each stage of demodulation accepted and passed on —
preambles, extended-squitter-shaped frames, CRC failures, decoded messages —
reported so that an empty message log distinguishes a silent band from frames
that are arriving and failing.
_Avoid_: Yield, error rate, statistics

## GSM synchronisation

**SCH**:
The GSM Synchronisation Channel: a modulated, coded burst on the BCCH carrier
that a receiver decodes to obtain the cell's identity code and timing.
_Avoid_: Sync burst, FCCH

**Extended training sequence**:
The fixed 64-bit pattern in the middle of the SCH burst used to locate the burst
and anchor bit timing before decoding.
_Avoid_: Preamble, midamble, pilot

**BSIC**:
The 6-bit Base Station Identity Code carried in the SCH, made of the Network
Colour Code and the Base station Colour Code.
_Avoid_: Cell id, station code

**NCC**:
The 3-bit Network Colour Code, the upper half of the BSIC, distinguishing
neighbouring operators' cells.
_Avoid_: Operator id

**BCC**:
The 3-bit Base station Colour Code, the lower half of the BSIC, distinguishing a
cell from its same-frequency neighbours.
_Avoid_: Sector id

**Reduced frame number**:
The compressed TDMA frame number (T1, T2, T3) carried in the SCH, from which the
full frame number is reconstructed.
_Avoid_: Timestamp, frame counter

**Frame-number continuity check**:
The single comparison kept between consecutive SCH decodes — that T1 has not
moved by more than one, which it cannot over a few seconds. It flags a decode
that cannot be right; it never substitutes a value of its own.
_Avoid_: Lock, tracker, clock, scheduler

**Burst analysis chart**:
A time-series visualization of intermediate decoder metrics (correlation, soft bits, phase) for a single recovered burst.
_Avoid_: Oscilloscope, logic analyzer

**Timing correlation landscape**:
A plot showing the training-sequence match score across a window of samples, revealing where the decoder locked onto the burst.
_Avoid_: Sync graph, peak finder

**Soft symbol magnitude**:
The absolute confidence value of a demodulated symbol before hard bit decisions or Viterbi decoding are applied.
_Avoid_: Power, amplitude, SNR

**Differential phase trajectory**:
The accumulated symbol-to-symbol phase change across a burst, illustrating the underlying GMSK modulation.
_Avoid_: FM waveform, phase drift

## LTE synchronisation and broadcast

**Primary synchronisation signal**:
The Zadoff-Chu sequence on the central 62 subcarriers of the last symbol of an
LTE half-frame, which a receiver finds first; it carries N_ID_2 and fixes the
symbol timing.
_Avoid_: PSS burst, LTE preamble, pilot

**Secondary synchronisation signal**:
The plus-or-minus-one sequence in the symbol before it, an interleaved pair of
length-31 m-sequences; it carries N_ID_1, says which half-frame this is, and so
fixes the frame boundary.
_Avoid_: SSS burst, sync word, training sequence

**Physical cell identity**:
The number 3 * N_ID_1 + N_ID_2, from 0 to 503, that the two synchronisation
signals together name. It identifies a cell to the physical layer and seeds
every scrambling sequence the cell uses.
_Avoid_: Cell ID, PCI number, base station identity

**Cell search**:
Finding the two synchronisation signals in a sample block and reading a cell
identity, a frame boundary, a cyclic-prefix length and a frequency offset out
of them. It decodes no message.
_Avoid_: Cell scan, acquisition, LTE lock

**Held cell**:
A cell whose Master Information Block has been read on this carrier, found in
a later sample block by looking where its frames have to begin instead of by a
cell search. It is measured in that block like any other.
_Avoid_: Tracked cell, locked cell, remembered cell, serving cell

**Picked cell**:
The one cell of a carrier a reader has asked to be shown. While there is one, no
other cell is reported in its place.
_Avoid_: Wanted cell, selected cell, locked cell

**Cyclic prefix**:
The copy of a symbol's tail placed in front of it, nine or ten samples under
the normal arrangement and thirty-two under the extended one. Which of the two
a cell uses is read from where the secondary sequence sits.
_Avoid_: Guard interval, header, preamble

**Cell-specific reference signal**:
The known symbols a cell transmits on every sixth subcarrier of certain
symbols, from which the channel is measured before anything is demodulated.
_Avoid_: Pilot tone, training sequence, sync signal

**Demodulation reference signal**:
The known symbols a 5G cell sends among a channel's own, from which that channel
is measured: on every fourth subcarrier of the broadcast channel and of a
control resource set, and on every second in some symbols of the shared channel.
In the broadcast channel, which of eight sequences they are gives the block
index.
_Avoid_: Pilot, pilot tone, training sequence

**Master Information Block**:
The 24-bit message the broadcast channel carries: downlink bandwidth, PHICH
configuration, and the eight high bits of the system frame number. The lowest
two bits of that frame number are not in the message -- they are which quarter
of the 40 ms period the transmission occupied.
_Avoid_: MIB packet, System Information, broadcast block

**5G Master Information Block**:
The 5G broadcast channel's message: the frame number and half frame, and where
to find SIB1's control channel, or that there is no SIB1. It is in every
synchronisation block, names no operator, and shares nothing with LTE's but the
name.
_Avoid_: MIB packet, NR SIB, broadcast block

**Synchronisation block**:
Four symbols of 240 subcarriers in which a 5G cell sends its two
synchronisation signals and its broadcast channel together. A cell repeats it
every 20 ms, once for each direction it transmits in, and the **block index**
says which direction.
_Avoid_: SSB burst, beacon, beam packet

**Subcarrier offset**:
The number in the 5G Master Information Block that says how far the
synchronisation block sits from the cell's resource blocks. Above 23 it is no
distance: it says that this block has no System Information Block 1, and
sometimes where another block has one.
_Avoid_: SSB offset, kSSB, frequency offset

**Antenna-port count**:
Whether a cell transmits on one, two or four ports, recovered from which of
three masks the broadcast channel's parity fits. It changes how the resource
elements are combined and is not known before the message decodes.
_Avoid_: MIMO order, antenna number, transmit mode

**Space-frequency block code**:
The Alamouti pairing across two neighbouring resource elements by which two or
four antenna ports carry the broadcast channel; undoing it recovers both
symbols with the interference between them cancelled.
_Avoid_: MIMO decode, diversity combining, beamforming

**Control format indicator**:
The number, from one to three, that says how many symbols of a subframe its
control region takes.
_Avoid_: PCFICH value, control region size, header length

**Control region**:
The first symbols of an LTE subframe, across the cell's whole width, that carry
downlink control information rather than data.
_Avoid_: PDCCH, control channel, control resource set, header

**Control resource set 0**:
The 5G counterpart of the control region for system information: a run of
resource blocks and one to three symbols that the 5G Master Information Block
points to, apart from the synchronisation block and wider than it.
_Avoid_: CORESET, PDCCH region, control region

**Downlink control information**:
The short message in LTE's control region, or a 5G control resource set, that
says which resource blocks carry a transmission and how it is coded. Its parity
is masked with the identity it is addressed to.
_Avoid_: DCI packet, grant, scheduling header

**System Information Block 1**:
The broadcast message, in LTE and in 5G, that says whose cell this is: its
operators, tracking area code and cell identity, and whether handsets may camp
on it. Unlike the Master Information Block it has to be located through downlink
control information first.
_Avoid_: SIB, System Information message, MIB extension

**System Information Block 2**:
The LTE broadcast message with what every handset on the cell shares. In it an
operator may say that 5G is offered around this cell. Nothing in it can say that
5G is not.
_Avoid_: 5G indicator, NSA flag, SIB1 extension

**System Information Block 24**:
The LTE broadcast message that names the 5G frequencies a handset may move to.
Many cells that say 5G is offered do not send it. The number is LTE's: 5G has
its own list of blocks with other meanings.
_Avoid_: 5G neighbour list, NR cell list

**On-demand block**:
A system information block that a 5G cell lists and does not send until a
handset asks for it. LTE has none: a cell sends all it lists.
_Avoid_: Missing block, optional block, dedicated signalling

**Tracking area code**:
The number an operator gives a group of cells within which a handset need not
announce that it has moved: 16 bits in LTE, 24 in 5G.
_Avoid_: LAC, location area, TAC region

**LTE cell identity**:
The 28-bit number that names one cell within its operator's network, carried in
System Information Block 1. It names a mast; the physical cell identity is
reused by many cells and names none.
_Avoid_: Physical cell identity, PCI, CI, eNodeB number

**5G cell identity**:
The 36-bit counterpart of the LTE cell identity, in 5G's System Information
Block 1. It names a mast as well.
_Avoid_: Physical cell identity, PCI, NCI, gNodeB number

**Shared channel**:
The resource blocks that downlink control information points to, and what is sent
in them. System Information Block 1 comes this way in LTE and in 5G.
_Avoid_: PDSCH, data channel, traffic channel

## FM broadcast and RDS

**FM multiplex**:
The demodulated content of an FM broadcast carrier, containing mono audio,
stereo information, a pilot, and optionally Radio Data System information.
_Avoid_: RF spectrum, audio channel, RDS message

**FM pilot**:
The 19 kHz reference within an FM multiplex that establishes the phase and
timing used to recover stereo audio and Radio Data System information.
_Avoid_: Calibration reference, carrier, RDS subcarrier

**Radio Data System**:
Digital information carried within an FM multiplex through which a station
identifies itself and describes its programme.
_Avoid_: Radio text, programme service name, FM audio

**RDS block**:
One protected unit of Radio Data System information, carrying data and an
offset word that identifies its position within a group.
_Avoid_: Sample block, packet, message

**RDS group**:
Four ordered RDS blocks that together carry one group type's fields.
_Avoid_: Message log, block, frame

**Programme identification**:
The stable code by which an RDS service identifies itself across its groups.
_Avoid_: Frequency, programme service name, callsign

**Programme service name**:
The short station name assembled from repeated RDS groups and shown only after
all of its segments agree.
_Avoid_: Callsign, radio text, programme identification

## TETRA synchronisation and broadcast

**TETRA dibit**:
Two transmitted bits represented by one differential phase step between
successive TETRA symbols.
_Avoid_: I/Q pair, pulse-position bit, absolute phase

**TETRA timeslot**:
One repeating interval of the TETRA downlink burst structure within which
synchronisation and broadcast information occupy defined positions.
_Avoid_: Sample block, frame, channel

**TETRA synchronisation block**:
The protected information in a synchronisation burst that identifies the
network and establishes its timing.
_Avoid_: Training sequence, sync word, sample block

**Extended colour code**:
The TETRA network identity used to descramble network-specific broadcast
information, comprising the mobile country code, mobile network code, and
colour code.
_Avoid_: BSIC, physical cell identity, encryption key

**Broadcast network channel**:
The TETRA broadcast information recovered after the synchronisation block has
provided the network's extended colour code.
_Avoid_: BCCH, synchronization block, traffic channel

## Short-range-device frames

**SRD frame**:
A bounded sequence of bits recovered by decoding Manchester-coded modulation
in an SRD transmission. It may match a recognised full or repeat structure or
remain a generic frame whose meaning is unknown.
_Avoid_: SRD transmission, undecoded burst, sample block

**SRD full frame**:
The recognised 80-bit SRD frame comprising a header, a 64-bit rolling payload,
and a trailer, sent at the start of a remote-control action.
_Avoid_: Long frame, key press, payload

**SRD repeat frame**:
The recognised 24-bit keepalive frame sent while a remote-control action is
held, whose tag identifies the preceding SRD full frame it repeats.
_Avoid_: Retransmission, duplicate full frame, short frame

## WiFi frames

**WiFi frame**:
One transmission between WiFi stations: a preamble, a signal field, and a
header with what it carries, ended by a frame check sequence.
_Avoid_: Packet, sample block, burst

**Frame header**:
The opening fields of a WiFi frame: its kind, its addresses and its sequence
number. It is never encrypted. What follows it is the frame's contents.
_Avoid_: Preamble, signal field, metadata

**Signal field**:
The few bits ahead of a WiFi frame that give its rate and length. It can be read
when the frame's own format cannot.
_Avoid_: Frame header, beacon

**Frame check sequence**:
The parity at the end of a WiFi frame that says whether all of it was received
as sent. A frame is believed only when it passes.
_Avoid_: Message CRC, checksum, signal field parity

**Unread frame**:
A WiFi frame whose format was recognised and whose header was not read, because
the decoder does not cover that format. One that fails its check is a failed
frame instead.
_Avoid_: Failed frame, encrypted frame, noise

**Beacon**:
The WiFi frame an access point repeats, about ten times a second, to describe
its network to anyone.
_Avoid_: Probe response, pilot, broadcast channel

**Probe request**:
The WiFi frame a device sends to ask which networks are near. It may name one it
has joined before.
_Avoid_: Beacon, diagnostic probe, connection attempt

**Access point**:
The station that runs a WiFi network on one channel, known by its address.
_Avoid_: Router, cell, hotspot

**WiFi network**:
What an access point's beacon describes. Several access points may give one
name, and each is a network of its own in a list.
_Avoid_: Channel, cell, name alone

**WiFi device**:
A station that is not an access point, known by its device address.
_Avoid_: Client, user, receiver

**Device address**:
The 48-bit address a WiFi frame gives for a station. It may be random and
changed from time to time, so one address is not always one device.
_Avoid_: ICAO address, IP address, identity
