  
**Communication protocol of programmable regulated power supply**

**This series of instruments adopts RS232 or USB or RS485 transmission standard to communicate with the computer. The details are as follows:**

Baud rate：1200，2400，4800，9600,19200  Default Value :9600  
Start bit：1  
Data bits：8  
Check bit：none  
Stop bit：1

Frame structure  
Message sending should start with a pause interval of at least 3.5 characters; The whole message frame must be a continuous data transmission stream. If there is a pause time of more than 3.5 characters before the frame is completed, the receiving device will refresh the incomplete message and assume that the next byte is the address field of a new message. Similarly, if a new message starts with the previous message in less than 3.5 characters, the receiving device will consider it as the continuation of the previous message.

The standard structure of a frame of information is as follows：

| Start | 1 | 2 | 3 | 4 | 5 | 6 | 7 | 8 | 9 | 10 | 11 | end |
| \< | 0 | 2 | 0 | 0 | 4 | 5 | 8 | 0 | 0 | 0 | 0 | \> |
| Start  byte | Address  byte | Function byte | Data byte 1 |  |  | Data byte 2 |  |  | Device address |  |  | End byte |

Function  
1\. Set voltage  
2\. Read voltage  
3.Set current  
4.Read current

Read voltage return data format:\<12012000000\> return 12V  
Read current return data format:\<14009300000\> \< The first digit in the back represents the CV CC state, 1 is the CV state (if from psu1, 2 if from psu2), C is the CC state, and the following value is the current value 9.3A  


\<12000000000\>   The return voltage is 0  CV  
\<C4000000000\>   The return current is 0  CC

|  |
| :---- |

Note: the addressing does not seem to apply to the duel power supply owned by the user. last three bytes are not address, rather the first byte is the address so for PSU 1: \<11012100000\>
ASCII sending\<01012100001\>indicates setting the power supply voltage of device address: 1 to 12.10V (RS4  
Hexadecimal transmission 3C 30 31 30 31 32 31 30 30 30 30 31 3E

Note: the addressing does not seem to apply to the duel power supply owned by the user. last three bytes are not address, rather the first byte is the address so for PSU 2: \<21012100000\>
ASCII sending\<01012100100\>indicates setting the power supply voltage of device address: 100 to 12.10V (R  
Hexadecimal transmission 3C 30 31 30 31 32 31 30 30 31 30 30 3E  
(Note:\<01012100001\>Convert to ASCII and send)

The data format is fixed in length, and if there is not enough length, use 0 to fill in

PC terminal reading voltage  
Example:\<12004580000\>  
Indicates reading 4.58V voltage on the dial  
Example:\<12004580001\>  
Indicates the reading device address: 1\. The voltage on the power dial is 4.58V

PC end reading current  
Example:\<14000183000\>  
Indicates reading 0.183A current on the dial  
Example:\<14000183001\>  
Indicates the reading device address: 1\. The current on the power dial is 0.183A


PC query voltage and current  on PSU 1
\<14000000000\> Query current  MCU return \<14000183000\>  -\> 000.183a
\<12000000000\> Query voltage  MCU return \<12004580000\>  -\> 004.580v

PC set voltage on PSU 2 to 004.58v
\<21004580000\> Set voltage  MCU return\<21OK0000000\>

PC set current  on PSU 2 to 006.920a
\<23006920000\> Set current  MCU return \<23OK0000000\>


                                                     
                                                                   VER:02  
                                                                  2023.8.11