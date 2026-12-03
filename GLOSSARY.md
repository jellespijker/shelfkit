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

**Kind**:
The app's own name for what sort of **node** or **edge** one is. The kit compares
kinds and never reads meaning into them.
_Avoid_: Type, class, category
