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

**Kind**:
The app's own name for what sort of **node** or **edge** one is. The kit compares
kinds and never reads meaning into them.
_Avoid_: Type, class, category
