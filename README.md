# IAP测试
**说明**：只完成了boot升级用串口，app里添加串口和wifi可以和上位机简单通讯。flash划分boot区、参数区、运行区、存储区三个区。没有以太网通信（手上还没有相关模块，暂时还没有弄）
<img width="1558" height="2166" alt="image" src="https://github.com/user-attachments/assets/54364919-0ed0-48c4-bb40-1616e9561613" />

### 第一步
先烧录了Boot和AppV1版本（无freeRTos和WiFi通信），运行正常。
<img width="1167" height="833" alt="image" src="https://github.com/user-attachments/assets/08127e80-e345-426d-8490-e090a78a953d" />


### 第二步
进行IAP升级，上位机发送AppV2的包
<img width="1262" height="881" alt="Pasted image 20261229232553" src="https://github.com/user-attachments/assets/2c9e0df5-63b1-4a3a-9245-f0b3e92a0acd" />

升级完成
<img width="1262" height="881" alt="Pasted image 20261229232629" src="https://github.com/user-attachments/assets/39dce964-c2dd-4550-b7aa-9beceaa62bb6" />

### 第三步：进行测试
串口打印数据
<img width="1167" height="1526" alt="Pasted image 20261229233126" src="https://github.com/user-attachments/assets/e9f03239-81e9-4979-9533-db4b7522e0fc" />

WIFI通信测试
<img width="1000" height="1525" alt="Pasted image 20261229233629" src="https://github.com/user-attachments/assets/9beaecc0-26f9-46be-a11d-f8773a9f73bc" />

测试完成没有问题
