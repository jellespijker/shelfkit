# shelfkit

Parts shared by apps that each keep a collection and a knowledge graph of it. The kit
knows nothing of what an app collects.

## Language

**Node**:
One thing a graph view draws, with a **kind**, a name and a colour. What it stands for
(a book, a person, a track, a label) is the app's to know.
_Avoid_: Thing, entity, vertex, item

**Edge**:
A connection between two **nodes**, with a **kind**. An app calls it by its own word
on screen (a relation, a link).
_Avoid_: Relation, link, connection, arc

**Ring**:
The **nodes** a graph view stands around the others, outside them: what the nodes
shown connect to beyond what is shown. They are held in place by their **edges**,
and the nodes inside never feel them. In `GraphDrawing` such a node is `outer`.
_Avoid_: Halo, satellites

**Guide**:
A circle an app draws on a graph view, with a label: a distance from a centre, say.
It pans and zooms with the **nodes**, and is none of them. Not a **ring**, which is
nodes.
_Avoid_: Orbit, band, circle

**Rim label**:
Words an app puts at one side of a graph view, which stay there as the view pans and
zooms: what lies beyond that side ("8 more").
_Avoid_: Edge label (an **edge** is a connection), border text

**Kind**:
The app's own name for what sort of **node** or **edge** one is. The kit compares
kinds and never reads meaning into them.
_Avoid_: Type, class, category

**Provider**:
Where a language model an app asks runs: a program, an API, a server. The app asks
it a system text, any **turns** and a prompt, and it answers in words or with a
**failure**.
_Avoid_: Backend, client, LLM

**Tier**:
What kind of work a request is, which decides its model. Main is for what a person
reads; quick is for reading and parsing into structure, done by a smaller model.
_Avoid_: Level, size

**Turn**:
One earlier part of a conversation with a **provider**: what was asked (`user`) or
answered (`assistant`). A request's prompt goes on from its turns.
_Avoid_: Message, exchange

**Failure**:
Why something couldn't be done, as a code and the words that fill it in, never as a
sentence. Each app words it where it shows it.
_Avoid_: Error message, reason string
