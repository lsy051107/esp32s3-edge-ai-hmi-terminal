set(src_dirs
            ADC
            SPI
            LCD
            24CXX
            XL9555
            IIC
            LEDC
            GPTIM
            ESPTIME
            UART
            EXIT
            KEY
            LED
            RMT_RX
            TEMP_SENSOR
            CAMERA)

set(include_dirs
                ADC
                SPI
                LCD
                24CXX
                XL9555
                IIC
                LEDC
                GPTIM
                ESPTIME
                UART
                EXIT
                KEY
                LED
                RMT_RX
                TEMP_SENSOR
                CAMERA)

set(requires
                esp_adc
                esp_timer
                driver
               espressif__esp32-camera
                )

idf_component_register(
    SRC_DIRS ${src_dirs}          # 源文件所在的目录列表
    INCLUDE_DIRS ${include_dirs}  # 头文件搜索路径
    REQUIRES ${requires}          # 依赖的其他组件
)

component_compile_options(-ffast-math -O3 -Wno-error=format -Wno-format)
