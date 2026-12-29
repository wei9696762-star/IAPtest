# IAP测试
**说明**：只完成了boot升级用串口，app里添加串口和wifi可以和上位机简单通讯。flash划分boot区、参数区、运行区、存储区三个区。没有以太网通信（手上还没有相关模块，暂时还没有弄）
![[attachments/图片1.png|256]]
### 第一步
先烧录了Boot和AppV1版本（无freeRTos和WiFi通信），运行正常。
![[03fafe3ed412be086145a13b24c67e60.png]]
### 第二步
进行IAP升级，上位机发送AppV2的包
![[Pasted image 20261229232553.png]]升级完成
![[Pasted image 20261229232629.png]]
### 第三步：进行测试
串口打印数据
![[Pasted image 20261229233126.png]]
WIFI通信测试
![[Pasted image 20261229233629.png]]
测试完成没有问题