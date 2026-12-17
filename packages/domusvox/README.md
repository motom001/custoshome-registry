# DomusVox

Lets your assistant use DomusVox through CustosHome: the same tools as DomusVox's own MCP server (rooms, walls, windows, furniture, devices, the fuse box, the house checks), but behind the rights matrix, the confirmation of every suggestion and the log of CustosHome. One connection in claude.ai is enough for DomusVox and every other system of the home.

## Set up

1. In DomusVox open **Workbench → AI assistants** and under **Give an AI access** create an access named for example `CustosHome`. Choose **Read**, or **Suggest** if the assistant may also suggest changes. Tick **Fuse box and circuits** only if it should see the electrics.
2. Copy the whole block under **Access for CustosHome** (or only the key `dvxai_…`); DomusVox shows it only once.
3. In CustosHome install this package and paste the block into **AI key** under **Settings**. CustosHome takes the key from it, and the address too when **Address of DomusVox** stays empty. Fill in the address (for example `http://192.168.1.40:4173`, without `/mcp`) when CustosHome reaches DomusVox at another address than the one in the block. The key is stored sealed and never shown again.
4. **Test connection** shows whether CustosHome reaches DomusVox with the key.

## Tools

The tools come from DomusVox and depend on what the key may do. They appear as `domusvox.house.<tool>`, for example `domusvox.house.describe_room` or `domusvox.house.suggest_place`.

- **Reading** (`list_homes`, `house_overview`, `describe_room`, `search_catalogue`, `house_state`, `check_house`, `list_rules`, `describe_fuse_box`, `list_suggestions`): open to a new connection.
- **Suggesting** (`suggest_place`, `suggest_part`, `suggest_circuit`, `suggest_remove`, `discard_suggestion`): a new connection does not see them. Allow them in the rights matrix; then each call still shows a preview and waits for your confirmation. Even then nothing in the house changes: DomusVox keeps the suggestion apart until a person accepts it under **Workbench → AI assistants**.

DomusVox never passes on the address of the home, the house memory, network or camera addresses; the fuse box only with a key that shares it.
