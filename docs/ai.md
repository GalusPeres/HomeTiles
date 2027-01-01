# Let AI build your pages

Tell Claude, ChatGPT or another AI app what you want, and it builds the page on your panel. Say "Make a page for the living room with the lights, the heating and the Sonos", and it is there a moment later. "A bit wider", "move the lamp to Lights" and "take that back" work too.

## Set it up once { #set-it-up }

You need v0.9.14 or later on the panel and for the Bridge, a panel connected directly to the Bridge, and an administrator account in Home Assistant.

1. **Allow it on the panel.** In the panel's [Web Admin](first-dashboard.md#open-the-web-admin), open **Settings > System** and switch on **Allow setup from Home Assistant** under **Security**. It is off from the start, and every panel has its own switch.
2. **Copy the address.** In Home Assistant, open **Settings > System > AI**. If the **Model Context Protocol** card shows **Enable**, select it. Then copy the address of **HomeTiles** under **Individual URLs**. With this one, the app can set up your panels, but it cannot control anything else in your home.
3. **Connect your AI app** with that address, as shown below, and sign in to Home Assistant when it asks.
4. **Say what you want.** For a first try: "What is on my panel?"

## Connect your app { #connect-your-app }

??? example "Claude, on the website or in the app"
    Claude connects from the internet, so your Home Assistant has to be reachable from outside.

    1. Open **Connectors** in Claude's settings and select **Add > Add custom connector**.
    2. Enter `HomeTiles` as the name, paste the address and select **Add**.
    3. Choose **Sign in now** and **Use Claude's published identity**, and select **Add**.
    4. Select **Connect** and log in to Home Assistant.

??? example "ChatGPT"
    ChatGPT's website connects from the internet as well, so your Home Assistant has to be reachable from outside.

    1. Open **Plugins** in ChatGPT, on the website or in the desktop app's settings, and add an MCP server.
    2. Enter `HomeTiles` as the name, paste the address and choose **OAuth** for the authentication.
    3. Create the plugin, select **Continue to Home Assistant** and log in.

??? example "Claude Code, only in your home network"
    Home Assistant does not have to be reachable from outside for this. Create a long-lived access token in your Home Assistant profile under **Security**, then:

    ```bash
    claude mcp add --transport http hometiles http://homeassistant.local:8123/api/mcp/hometiles --header "Authorization: Bearer YOUR_TOKEN"
    ```

The names of buttons in these apps change now and then; Home Assistant keeps [its own guide](https://www.home-assistant.io/integrations/mcp_server/) for them.

## Good to know { #good-to-know }

**What it finds.** The assistant finds your entities by name, room or device. With a [Web Admin password](web-admin.md#web-admin-password) these are all of them, without one only those you [released in the Bridge](bridge.md#entities).

**What it can do.** It knows every tile type with its sizes and options, and gets a few rules for a tidy page. When a tile gets a new place or grows, the others make room, as when you drag it in the Web Admin. A whole page goes to the panel in one step, and "take that back" undoes one change after the other. It can also set the panel's brightness, standby, screensaver, theme, rotation and night mode, and take a screenshot. An app in your home network, like Claude Code, can look at that picture itself.

**What it cannot do.** It does not reach passwords, the network, files or updates, and only an administrator of Home Assistant can use it.

Your automations and scripts can do the same, with [actions in Home Assistant](home-assistant.md#assistant).
