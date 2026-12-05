# SOC 3010 Term Project - Team 09 (section 004)

**Team number:** 09
**Team leader:** Muhammadqodir

## Members and component owners

| Member | ID | Component |
|---|---|---|
| Muhammadqodir (leader) | U2410233 | ? |
| Ikromjon | U2410241 | ? |
| Akmal | U2410276 | ? |
| Shoma'ruf | U2410229 | ? |
| Abdulloh | U2410231 | ? |
| Sharofiddin | U2410240 | ? |

Components: Protocol and client / Scheduler and policy / Worker and limits / Durability and recovery / Operations and report / Testing and load

## Build and run

    make
    ./server 5000
    ./worker <server-ip> 5000 1
    ./client <server-ip> 5000 submit "echo hello" 10
